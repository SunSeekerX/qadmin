#!/usr/bin/env bash
set -euo pipefail

# ============================================================
# Kotlin 后端部署脚本 -- Docker（对齐 server_java/deploy.sh 契约）
#
# 用法: bash deploy.sh <IMAGE_NAME> <TAG> <ENV> <MODE>
# MODE: source=从源码构建镜像 / image=加载预构建镜像
#
# 示例: bash deploy.sh qadmin_kotlin 42 production image
#       bash deploy.sh qadmin_kotlin 42 production source
#
# 目录结构（多后端共库并行：每后端独占子目录 + shared 共享上传）:
#   /data/docker/qadmin/kotlin/    Kotlin 独占 (.env.<env>, logs)
#   /data/docker/qadmin/shared/    所有后端共享 (uploads，nginx 直接 serve)
# .env.<env> 含密钥（JWT/DB/REDIS），不进镜像，首次部署手动放置，--env-file 注入
# ============================================================

IMAGE_NAME="${1:?用法: bash deploy.sh <IMAGE_NAME> <TAG> <ENV> <MODE>}"
IMAGE_TAG="${2:?用法: bash deploy.sh <IMAGE_NAME> <TAG> <ENV> <MODE>}"
DEPLOY_ENV="${3:-production}"
DEPLOY_MODE="${4:-image}"

# [人工决策-2026-08-07 12:08:45] 单实例互斥(flock)，与 server_go/deploy.sh 同款：
# 按固定容器名做 rename/stop/run，两份并发会互相抢 ${CONTAINER} 与 ${CONTAINER}_old。
# 触发场景：Jenkins 超时重试(execTimeout 不覆盖 SFTP 建连，超时不代表远端已停)、手动重跑、多 job 并发。
# 阻塞等待而非拒绝：部署幂等且自带蓝绿回滚，排队执行结果收敛。
LOCK_FILE="/var/lock/qadmin_deploy_kotlin.lock"
if command -v flock &> /dev/null; then
    # fd 持锁到进程退出(fd 关闭即释放)，无需 trap 清理，异常退出也不残留死锁。
    # 不用 `exec flock ... "$0" "$@"` 重入：$0 是调用方给的相对名(Jenkins 用
    # `bash deploy.sh` 调)，flock 走 execvp 会在 PATH 里找它而非当前目录，必然 ENOENT。
    echo "acquiring deploy lock (${LOCK_FILE}, timeout 40min)..."
    exec 9>"$LOCK_FILE"
    if ! flock -w 2400 9; then
        echo "ERROR: 获取部署锁超时(40min)，另一次部署仍在进行中"
        exit 1
    fi
else
    echo "WARN: flock 未安装，跳过并发保护(并发部署会互相抢同一容器)"
fi

BASE_DIR="/data/docker/qadmin"
DIR="${BASE_DIR}/kotlin"
SHARED_DIR="${BASE_DIR}/shared"
ENV_FILE="${DIR}/.env.${DEPLOY_ENV}"

case "$DEPLOY_ENV" in
    production)    CONTAINER="qadmin_kotlin";    DEFAULT_PORT=9312 ;;
    production_hk) CONTAINER="qadmin_kotlin_hk"; DEFAULT_PORT=9313 ;;
    *) echo "ERROR: unknown DEPLOY_ENV: $DEPLOY_ENV"; exit 1 ;;
esac

echo "========================================"
echo " deploy ${IMAGE_NAME}:${IMAGE_TAG}"
echo " env: ${DEPLOY_ENV}  mode: ${DEPLOY_MODE}  container: ${CONTAINER}"
echo " time: $(date '+%Y-%m-%d %H:%M:%S')"
echo "========================================"

# ==================== bootstrap ====================

if ! command -v docker &> /dev/null; then
    echo "ERROR: Docker not installed"
    exit 1
fi

mkdir -p "${DIR}/logs" "${SHARED_DIR}/uploads"
cd "$DIR"

if [ ! -f "$ENV_FILE" ]; then
    echo "ERROR: env file not found: $ENV_FILE"
    echo "first deploy: place .env.${DEPLOY_ENV} (from .env.production.example) into ${DIR}/"
    exit 1
fi

# ==================== 1. build/load image (old container keeps running) ====================

if [ "$DEPLOY_MODE" = "source" ]; then
    echo "[1/4] extract source + docker build (old container keeps running)..."
    rm -rf _src
    mkdir -p _src
    # 蓝绿 rollback trap 尚未安装：本阶段(解压/构建)失败自清 _src/ + 源码包，避免残留在部署目录
    trap 'echo "ERROR: source build failed"; rm -rf _src src_bundle.tar.gz; exit 1' ERR
    tar -xzf src_bundle.tar.gz -C _src
    docker build -t "${IMAGE_NAME}:${IMAGE_TAG}" _src/
    trap - ERR
    rm -rf _src src_bundle.tar.gz
else
    echo "[1/4] docker load..."
    if ! command -v zstd &> /dev/null; then
        echo "installing zstd..."
        (apt-get update -qq && apt-get install -y -qq zstd) 2>/dev/null \
            || apk add --no-cache zstd 2>/dev/null \
            || { echo "ERROR: failed to install zstd"; exit 1; }
    fi
    zstd -d "${IMAGE_NAME}.tar.zst" --stdout | docker load
    rm -f "${IMAGE_NAME}.tar.zst"
fi

# ==================== rollback ====================

OLD_CONTAINER="${CONTAINER}_old"

rollback() {
    echo "rolling back..."
    docker rm -f "$CONTAINER" 2>/dev/null || true
    if docker inspect "$OLD_CONTAINER" &>/dev/null; then
        docker rename "$OLD_CONTAINER" "$CONTAINER"
        docker start "$CONTAINER"
        echo "rolled back to previous version"
    else
        echo "WARNING: no previous version to rollback (first deploy)"
    fi
}

# ==================== 2. stop old container (rename + keep for rollback) ====================

echo "[2/4] stop old container..."
docker rm -f "$OLD_CONTAINER" 2>/dev/null || true
if docker inspect "$CONTAINER" &>/dev/null; then
    docker rename "$CONTAINER" "$OLD_CONTAINER"
    docker stop --time=35 "$OLD_CONTAINER"
fi

trap 'rollback; exit 1' ERR

# ==================== clean logs ====================

echo "clean logs..."
rm -rf "${DIR}/logs"
mkdir -p "${DIR}/logs"
chmod 777 "${DIR}/logs"  # 容器内非 root(uid 10001)需可写挂载目录

# ==================== 3. start new container ====================

echo "[3/4] start container..."
docker run -d \
    --name "$CONTAINER" \
    --network=host \
    --restart=unless-stopped \
    --memory=2g \
    --stop-signal SIGTERM \
    --log-opt max-size=50m --log-opt max-file=3 \
    --env-file "$ENV_FILE" \
    --env APP_ENV="${DEPLOY_ENV}" \
    --env TZ=UTC \
    -v "${DIR}/logs:/app/data/logs" \
    -v "${SHARED_DIR}/uploads:/app/data/uploads" \
    "${IMAGE_NAME}:${IMAGE_TAG}"

# ==================== 4. health check ====================

echo "[4/4] waiting for startup..."
# 端口/前缀取自 env 文件 SERVER_PORT/API_GLOBAL_PREFIX，缺省按环境默认（健康检查走全局前缀根路径）
DEPLOY_PORT=$(grep -E '^\s*SERVER_PORT=' "$ENV_FILE" | tail -1 | cut -d= -f2 | tr -d ' "')
DEPLOY_PORT="${DEPLOY_PORT:-$DEFAULT_PORT}"
DEPLOY_PREFIX=$(grep -E '^\s*API_GLOBAL_PREFIX=' "$ENV_FILE" | tail -1 | cut -d= -f2 | tr -d ' "')
DEPLOY_PREFIX="${DEPLOY_PREFIX:-/api-kotlin}"

HEALTHY=false
for i in $(seq 1 60); do
    if curl -sf "http://localhost:${DEPLOY_PORT}${DEPLOY_PREFIX}/" > /dev/null 2>&1; then
        echo "service ready (${i}s)"
        HEALTHY=true
        break
    fi
    sleep 1
done

trap - ERR

if [ "$HEALTHY" = true ]; then
    docker rm -f "$OLD_CONTAINER" 2>/dev/null || true
else
    echo "ERROR: no response after 60s, rolling back..."
    docker logs --tail 50 "$CONTAINER"
    rollback
    exit 1
fi

# keep latest 3 image versions
docker images "$IMAGE_NAME" --format '{{.Tag}}' \
    | grep -E '^[0-9]+$' \
    | sort -rn \
    | tail -n +4 \
    | xargs -r -I{} docker rmi "${IMAGE_NAME}:{}" 2>/dev/null || true

echo "========================================"
echo " deploy complete!"
echo " container: $(docker ps --filter name="^${CONTAINER}$" --format '{{.Status}}')"
echo "========================================"

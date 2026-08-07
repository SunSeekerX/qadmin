#!/usr/bin/env bash
set -euo pipefail

# ============================================================
# C# 后端部署脚本 -- Docker（与 server_go/deploy.sh 同构）
#
# 用法: bash deploy.sh <IMAGE_NAME> <TAG> <ENV> <MODE>
# MODE: source=从源码构建镜像 / image=加载预构建镜像
#
# 示例: bash deploy.sh qadmin_csharp 42 production image
#       bash deploy.sh qadmin_csharp 42 production source
#
# 目录结构（多后端共库并行：每后端独占子目录 + shared 共享上传）:
#   /data/docker/qadmin/csharp/    C# 独占 (appsettings.<Env>.json, logs)
#   /data/docker/qadmin/shared/    所有后端共享 (uploads，nginx 直接 serve)
# 配置 appsettings.<Env>.json 含密钥（含 JwtSecret，须与其它后端一致），不进镜像，挂载到 /app（只读）
# ============================================================

IMAGE_NAME="${1:?用法: bash deploy.sh <IMAGE_NAME> <TAG> <ENV> <MODE>}"
IMAGE_TAG="${2:?用法: bash deploy.sh <IMAGE_NAME> <TAG> <ENV> <MODE>}"
DEPLOY_ENV="${3:-production}"
DEPLOY_MODE="${4:-image}"

# [人工决策-2026-08-07 12:08:45] 单实例互斥(flock)，与 server_go/deploy.sh 同款：
# 按固定容器名做 rename/stop/run，两份并发会互相抢 ${CONTAINER} 与 ${CONTAINER}_old。
# 触发场景：Jenkins 超时重试(execTimeout 不覆盖 SFTP 建连，超时不代表远端已停)、手动重跑、多 job 并发。
# 阻塞等待而非拒绝：部署幂等且自带蓝绿回滚，排队执行结果收敛。
LOCK_FILE="/var/lock/qadmin_deploy_csharp.lock"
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
DIR="${BASE_DIR}/csharp"
SHARED_DIR="${BASE_DIR}/shared"

# APP_ENV 首字母大写选 appsettings 文件（Program.cs: production → appsettings.Production.json）
ENV_FILE_NAME="appsettings.$(printf '%s' "${DEPLOY_ENV:0:1}" | tr '[:lower:]' '[:upper:]')${DEPLOY_ENV:1}.json"
CONFIG_FILE="${DIR}/${ENV_FILE_NAME}"
CONTAINER="qadmin_csharp"

echo "========================================"
echo " deploy ${IMAGE_NAME}:${IMAGE_TAG}"
echo " env: ${DEPLOY_ENV}"
echo " mode: ${DEPLOY_MODE}"
echo " container: ${CONTAINER}"
echo " time: $(date '+%Y-%m-%d %H:%M:%S')"
echo "========================================"

# ==================== bootstrap ====================

if ! command -v docker &> /dev/null; then
    echo "ERROR: Docker not installed"
    exit 1
fi

mkdir -p "${DIR}/logs"
mkdir -p "${SHARED_DIR}/uploads"

cd "$DIR"

if [ ! -f "$CONFIG_FILE" ]; then
    echo "ERROR: config file not found: $CONFIG_FILE"
    echo "first deploy: transfer ${ENV_FILE_NAME}（填好 Db/Redis/JwtSecret）to ${DIR}/"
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

# 端口从 appsettings 的 "Port" 读，缺省 9612；用 App__Port 同时驱动 Kestrel 监听与健康检查端口
DEPLOY_PORT=$(grep -oE '"Port"[[:space:]]*:[[:space:]]*[0-9]+' "$CONFIG_FILE" | grep -oE '[0-9]+' | head -1)
DEPLOY_PORT="${DEPLOY_PORT:-9612}"

echo "[3/4] start container..."
docker run -d \
    --name "$CONTAINER" \
    --network=host \
    --restart=unless-stopped \
    --memory=2g \
    --stop-signal SIGTERM \
    --log-opt max-size=50m --log-opt max-file=3 \
    --env APP_ENV="$(printf '%s' "${DEPLOY_ENV:0:1}" | tr '[:lower:]' '[:upper:]')${DEPLOY_ENV:1}" \
    --env App__Port="${DEPLOY_PORT}" \
    --env App__UploadPath=/app/data/uploads \
    --env TZ=UTC \
    -v "${CONFIG_FILE}:/app/${ENV_FILE_NAME}:ro" \
    -v "${DIR}/logs:/app/data/logs" \
    -v "${SHARED_DIR}/uploads:/app/data/uploads" \
    "${IMAGE_NAME}:${IMAGE_TAG}"

# ==================== 4. health check ====================

echo "[4/4] waiting for startup..."
# 根路由 / 返回 {code:200}（Program.cs MapGet("/")），免 /api-cs 前缀
HEALTHY=false
for i in $(seq 1 60); do
    if curl -sf "http://localhost:${DEPLOY_PORT}/" > /dev/null 2>&1; then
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

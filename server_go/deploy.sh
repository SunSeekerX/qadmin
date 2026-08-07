#!/usr/bin/env bash
set -euo pipefail

# ============================================================
# Go 后端部署脚本 -- Docker
#
# 用法: bash deploy.sh <IMAGE_NAME> <TAG> <ENV> <MODE>
# MODE: source=装配 Jenkins 编译好的二进制成瘦镜像 / image=加载预构建镜像
#       （source 的语义与其余 11 后端不同，见下方 [人工决策-2026-08-07 11:34:12]）
#
# 示例: bash deploy.sh qadmin_go 42 production image
#       bash deploy.sh qadmin_go 42 production source
#
# 目录结构（多后端共库并行：每后端独占子目录 + shared 共享上传）:
#   /data/docker/qadmin/go/        Go 独占 (config/, logs)
#   /data/docker/qadmin/shared/    所有后端共享 (uploads，nginx 直接 serve)
# 配置 config/config.${ENV}.yaml 含密钥，不进镜像，挂载到 /app/config（只读）
# ============================================================

IMAGE_NAME="${1:?用法: bash deploy.sh <IMAGE_NAME> <TAG> <ENV> <MODE>}"
IMAGE_TAG="${2:?用法: bash deploy.sh <IMAGE_NAME> <TAG> <ENV> <MODE>}"
DEPLOY_ENV="${3:-production}"
DEPLOY_MODE="${4:-image}"

# [人工决策-2026-08-07 12:08:45] 单实例互斥(flock)：本脚本按固定容器名做 rename/stop/run，
# 两份并发跑会互相抢同一个 ${CONTAINER} 与 ${CONTAINER}_old（A 的回滚链撞上 B 的部署链，
# 可能把刚起好的新容器当成 old 删掉）。触发场景：Jenkins 超时重试(execTimeout 不覆盖 SFTP 建连，
# 超时不代表远端已停)、手动重跑、多 job 并发。
# 与 reset_data.sh 的"拒绝"不同，这里阻塞等待：部署幂等且自带蓝绿回滚，排队执行结果收敛；
# 超时上限 20min 防永久堆积。
LOCK_FILE="/var/lock/qadmin_deploy_go.lock"
if command -v flock &> /dev/null; then
    # fd 持锁到进程退出(fd 关闭即释放)，无需 trap 清理，异常退出也不残留死锁。
    # 不用 `exec flock ... "$0" "$@"` 重入：$0 是调用方给的相对名(Jenkins 用
    # `bash deploy.sh` 调)，flock 走 execvp 会在 PATH 里找它而非当前目录，必然 ENOENT。
    echo "acquiring deploy lock (${LOCK_FILE}, timeout 20min)..."
    exec 9>"$LOCK_FILE"
    if ! flock -w 1200 9; then
        echo "ERROR: 获取部署锁超时(20min)，另一次部署仍在进行中"
        exit 1
    fi
else
    echo "WARN: flock 未安装，跳过并发保护(并发部署会互相抢同一容器)"
fi

BASE_DIR="/data/docker/qadmin"
DIR="${BASE_DIR}/go"
SHARED_DIR="${BASE_DIR}/shared"
CONFIG_FILE="${DIR}/config/config.${DEPLOY_ENV}.yaml"

# [人工决策-2026-08-06 22:30:09] Go 只保留 production 单一生产环境，退出全后端 production_hk 契约
# （其余 11 个后端仍有 production/production_hk 两档）：hk/ai01 的 config 已删除，留着分支只会
# 在选错环境时因缺 config 失败得更晚、更难查。ENV 白名单收在此处，Jenkinsfile 的 choices 也只列 production。
case "$DEPLOY_ENV" in
    production)
        CONTAINER="qadmin_go"
        ;;
    *)
        echo "ERROR: unknown DEPLOY_ENV: $DEPLOY_ENV"
        exit 1
        ;;
esac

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

mkdir -p "${DIR}/config" "${DIR}/logs"
mkdir -p "${SHARED_DIR}/uploads"

cd "$DIR"

if [ ! -f "$CONFIG_FILE" ]; then
    echo "ERROR: config file not found: $CONFIG_FILE"
    echo "first deploy: transfer config.${DEPLOY_ENV}.yaml to ${DIR}/config/"
    exit 1
fi

# ==================== 1. build/load image (old container keeps running) ====================

if [ "$DEPLOY_MODE" = "source" ]; then
    # [人工决策-2026-08-07 11:34:12] Go 的 source 模式语义 = 「Jenkins 编译好的二进制 + 瘦镜像装配」，
    # 不是其余 11 后端的「传源码目标机全量 build」。原做法在目标机从零编译整个依赖树（gin/gorm/go-redis…），
    # 小配置机要好几分钟；Go 交叉编译零负担(CGO_ENABLED=0 静态)，编译放 Jenkins（workspace 的
    # GOCACHE 跨构建持久、增量几十秒），目标机只跑一层 COPY。容器形态/蓝绿切换/entrypoint 日志轮转不变。
    # bundle 内容：qadmin_go + docker-entrypoint.sh + Dockerfile(重命名自 Dockerfile.bin)。
    echo "[1/4] assemble image from prebuilt binary (old container keeps running)..."
    rm -rf _src
    mkdir -p _src
    # 蓝绿 rollback trap 尚未安装：本阶段(解压/构建)失败自清 _src/ + 包，避免残留在部署目录
    trap 'echo "ERROR: binary assemble failed"; rm -rf _src src_bundle.tar.gz; exit 1' ERR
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

# ==================== 3. start new container ====================

echo "[3/4] start container..."
docker run -d \
    --name "$CONTAINER" \
    --network=host \
    --restart=unless-stopped \
    --memory=2g \
    --stop-signal SIGTERM \
    --log-opt max-size=50m --log-opt max-file=3 \
    --env APP_ENV="${DEPLOY_ENV}" \
    --env TZ=UTC \
    -v "${DIR}/config:/app/config:ro" \
    -v "${DIR}/logs:/app/data/logs" \
    -v "${SHARED_DIR}/uploads:/app/data/uploads" \
    "${IMAGE_NAME}:${IMAGE_TAG}"

# ==================== 4. health check ====================

echo "[4/4] waiting for startup..."
# 窗口取 -A12 而非 -A5：app: 块内注释行会把 port:/api_prefix: 往下推（决策注释就占了 3 行），
# 窗口太窄会静默取不到值、落到 fallback 上，健康检查打错端口被误判 unhealthy。
DEPLOY_PORT=$(grep -A12 '^app:' "$CONFIG_FILE" | grep 'port:' | head -1 | awk '{print $2}')
DEPLOY_PORT="${DEPLOY_PORT:-9722}"
DEPLOY_PREFIX=$(grep -A12 '^app:' "$CONFIG_FILE" | grep 'api_prefix:' | head -1 | awk '{print $2}')
DEPLOY_PREFIX="${DEPLOY_PREFIX:-/api-go}"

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

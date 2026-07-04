#!/bin/sh
set -e

# 与 server/docker-entrypoint-bun.sh 同款：stdout/stderr tee 双写（保留 docker logs + 落盘），copytruncate 轮转
KILL_TIMEOUT=30
LOG_DIR="./data/logs"
APP_LOG="$LOG_DIR/app.log"
ERR_LOG="$LOG_DIR/err.log"
MAX_LOG_SIZE=52428800  # 50MB
RETAIN=5
ROTATE_INTERVAL=30

rotate_log() {
    log_file="$1"
    [ -f "$log_file" ] || return 0
    size=$(stat -c%s "$log_file" 2>/dev/null) || return 0
    [ "$size" -gt "$MAX_LOG_SIZE" ] || return 0

    # 删除最老的一份
    rm -f "${log_file}.${RETAIN}.gz"

    # 右移 .N.gz -> .(N+1).gz
    i=$((RETAIN - 1))
    while [ $i -ge 1 ]; do
        [ -f "${log_file}.${i}.gz" ] && mv "${log_file}.${i}.gz" "${log_file}.$((i + 1)).gz"
        i=$((i - 1))
    done

    # copytruncate: cp 后清空原文件，tee 的 fd 不受影响
    cp "$log_file" "${log_file}.1"
    : > "$log_file"
    gzip "${log_file}.1"
    echo "[logrotate] rotated: $log_file"
}

mkdir -p "$LOG_DIR"

# 后台日志轮转
(while true; do
    sleep "$ROTATE_INTERVAL"
    rotate_log "$APP_LOG"
    rotate_log "$ERR_LOG"
done) &
ROTATE_PID=$!

# 用管道写日志同时保留 stdout/stderr 给 docker logs（mkfifo 避免 process substitution，ash 不支持）
STDOUT_FIFO=$(mktemp -u /tmp/stdout_fifo.XXXXXX)
STDERR_FIFO=$(mktemp -u /tmp/stderr_fifo.XXXXXX)
mkfifo "$STDOUT_FIFO" "$STDERR_FIFO"

tee -a "$APP_LOG" < "$STDOUT_FIFO" &
TEE_OUT_PID=$!
tee -a "$ERR_LOG" < "$STDERR_FIFO" >&2 &
TEE_ERR_PID=$!

uvicorn app.main:app --host 0.0.0.0 --port ${SERVER_PORT:-9512} > "$STDOUT_FIFO" 2> "$STDERR_FIFO" &
APP_PID=$!

# 优雅关闭
shutdown() {
    echo "[entrypoint] SIGTERM received, graceful shutdown (timeout: ${KILL_TIMEOUT}s)..."
    kill -TERM "$APP_PID" 2>/dev/null || true

    i=0
    while [ $i -lt $KILL_TIMEOUT ]; do
        if ! kill -0 "$APP_PID" 2>/dev/null; then
            echo "[entrypoint] Process exited gracefully"
            cleanup
            exit 0
        fi
        sleep 1
        i=$((i + 1))
    done

    echo "[entrypoint] Timeout reached, force killing..."
    kill -9 "$APP_PID" 2>/dev/null || true
    cleanup
    exit 1
}

cleanup() {
    kill "$ROTATE_PID" 2>/dev/null || true
    kill "$TEE_OUT_PID" 2>/dev/null || true
    kill "$TEE_ERR_PID" 2>/dev/null || true
    rm -f "$STDOUT_FIFO" "$STDERR_FIFO"
}

trap shutdown TERM INT

wait "$APP_PID"
EXIT_CODE=$?
cleanup
exit $EXIT_CODE

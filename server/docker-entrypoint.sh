#!/bin/sh
set -e

# qadmin 无需播种数据；此 entrypoint 作为统一 hook 点保留，当前为纯透传
# 如未来需要播种（COPY 种子到 /app/_seed/... 后）在此处加 seed_if_empty 调用
seed_if_empty() {
    src="$1"
    dst="$2"
    if [ -d "$src" ] && [ -z "$(ls -A "$dst" 2>/dev/null)" ]; then
        echo "[entrypoint] 播种: $dst"
        mkdir -p "$dst"
        cp -r "$src"/* "$dst"/
    fi
}

exec "$@"

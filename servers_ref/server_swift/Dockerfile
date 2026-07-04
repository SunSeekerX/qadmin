# ============================================================
# Stage 1: swift build -c release（静态链接 Swift 运行时，runtime 无需 Swift 工具链）
# ============================================================
FROM swift:5.10-jammy AS builder

RUN apt-get update -qq \
    && apt-get install -y -qq --no-install-recommends libssl-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src

# 先解析依赖（利用层缓存；.dockerignore 排除 Package.resolved，每次构建按 Package.swift 版本约束解析）
COPY Package.swift ./
RUN swift package resolve

COPY Sources ./Sources
RUN swift build -c release --static-swift-stdlib \
    && mkdir -p /staging \
    && cp "$(swift build -c release --show-bin-path)/App" /staging/

# ============================================================
# Stage 2: 运行时（ubuntu jammy + 二进制，非 root；Vapor 官方模板同款）
# ============================================================
FROM ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update -qq \
    && apt-get install -y -qq --no-install-recommends tini curl ca-certificates tzdata \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -r -u 10001 -m app

WORKDIR /app
COPY --from=builder /staging/App ./App
# 构建期兜底：动态库缺失直接 fail 构建，不留到运行期
RUN ldd ./App | grep 'not found' && exit 1 || true

COPY docker-entrypoint.sh ./docker-entrypoint.sh
RUN chmod +x docker-entrypoint.sh && mkdir -p /app/data/uploads /app/data/logs && chown -R app:app /app
USER app

# SERVER_PORT 同时驱动监听端口与健康检查；默认 10112，可被 env-file 覆盖。
# 其余配置（JWT_SECRET/DB_*/REDIS_* 等）由 --env-file 注入，关键项缺失 Env.swift fail-fast
ENV TZ=UTC APP_ENV=production SERVER_PORT=10112 UPLOAD_PATH=/app/data/uploads

EXPOSE 10112

# 无根路由，未匹配路径返回 404 JSON；有 HTTP 响应即视为进程存活
HEALTHCHECK --interval=30s --timeout=5s --start-period=15s --retries=3 \
    CMD curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:${SERVER_PORT:-10112}/" | grep -qE '^(2|3|4)' || exit 1

# entrypoint 负责日志落盘（tee 双写 app.log/err.log）+ copytruncate 轮转（50MB×5 gz），/app/App 启动内嵌其中，对齐 server_go/docker-entrypoint.sh
ENTRYPOINT ["tini", "--", "./docker-entrypoint.sh"]

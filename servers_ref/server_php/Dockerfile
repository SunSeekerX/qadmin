# ============================================================
# Stage 1: composer 装生产依赖 + 优化 autoload（需源码在场以构建 classmap）
# ============================================================
FROM composer:2 AS vendor
WORKDIR /app
# .dockerignore 已排除 vendor/runtime/.env，构建上下文干净
COPY . .
RUN composer install --no-dev --no-interaction --prefer-dist --optimize-autoloader

# ============================================================
# Stage 2: 运行时（php-cli + Workerman 必备扩展，非 root）
# ============================================================
FROM php:8.3-cli-bookworm

RUN apt-get update -qq \
    && apt-get install -y -qq --no-install-recommends libonig-dev tini curl \
    && docker-php-ext-install -j"$(nproc)" pdo_mysql pcntl posix sockets mbstring opcache \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -r -u 10001 -m app

WORKDIR /app

# 从 vendor stage 整体拷贝（源码 + vendor）
COPY --from=vendor /app ./
COPY docker-entrypoint.sh ./docker-entrypoint.sh

RUN chmod +x docker-entrypoint.sh && mkdir -p /app/runtime /app/data/uploads && chown -R app:app /app
USER app

# SERVER_PORT 同时驱动 Webman 监听端口（config/server.php 读取）与健康检查；默认 9912，可被 env-file 覆盖
# 注意：Webman 自身默认 9911，这里显式钉 9912 与文档/EXPOSE 对齐，避免不传 SERVER_PORT 时监听 9911 的偏差
ENV APP_ENV=production TZ=UTC SERVER_PORT=9912

# 生产端口由 SERVER_PORT 决定（默认 9912）；.env.production 与 server_data 共享目录由宿主机挂载
EXPOSE 9912

HEALTHCHECK --interval=30s --timeout=5s --start-period=20s --retries=3 \
    CMD curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:${SERVER_PORT:-9912}/" | grep -qE '^(2|3|4)' || exit 1

# 容器内前台运行（不加 -d），Workerman master 作为前台进程；php start.php start 内嵌于 entrypoint
# entrypoint 负责日志落盘（tee 双写 app.log/err.log）+ copytruncate 轮转（50MB×5 gz），对齐 server_go/docker-entrypoint.sh
# 应用日志与 Workerman 框架日志都已收口 stdout/stderr（config/log.php + config/server.php），统一由 entrypoint tee 落盘轮转
ENTRYPOINT ["tini", "--", "./docker-entrypoint.sh"]

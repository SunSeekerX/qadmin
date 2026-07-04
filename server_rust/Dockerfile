# syntax=docker/dockerfile:1
# ============================================================
# Stage 1: build (debian-bookworm, rustls 无需 OpenSSL)
# BuildKit cache mount 缓存 cargo registry + target，缓解全量重编译
# 构建需 BuildKit：DOCKER_BUILDKIT=1 docker build ...（Jenkins/新版 docker 默认开）
# ============================================================
FROM rust:1-bookworm AS builder

WORKDIR /app

COPY . .

# cache mount 不会进最终镜像；编译完把二进制拷出 target（cache 目录构建结束即卸载）
RUN --mount=type=cache,target=/usr/local/cargo/registry \
    --mount=type=cache,target=/app/target \
    cargo build --release -p qadmin_app \
    && cp target/release/qadmin_app /app/qadmin_app

# ============================================================
# Stage 2: runtime (debian-slim, 仅需 CA 证书 + 时区 + curl 健康检查)
# ============================================================
FROM debian:bookworm-slim

RUN apt-get update -qq \
    && apt-get install -y -qq --no-install-recommends ca-certificates tzdata curl \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app

COPY --from=builder /app/qadmin_app ./qadmin_app
COPY docker-entrypoint.sh ./docker-entrypoint.sh

# 容器内数据目录：日志 + 上传（与 nest 对齐，宿主机挂载到此）
RUN chmod +x docker-entrypoint.sh && mkdir -p /app/data/logs /app/data/uploads

ENV TZ=UTC

# 生产 9812；app 自身用 dotenvy 读 /app/.env.${APP_ENV}（宿主机挂载，含密钥不进镜像）
EXPOSE 9812

# 靠 APP_ENV 选 .env 文件：docker run --env APP_ENV=production
# entrypoint 负责日志落盘（tee 双写 app.log/err.log）+ copytruncate 轮转（50MB×5 gz），对齐 server/docker-entrypoint-bun.sh
ENTRYPOINT ["./docker-entrypoint.sh"]

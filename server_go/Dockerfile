# syntax=docker/dockerfile:1
# ============================================================
# Stage 1: build (纯 Go, CGO_ENABLED=0 静态编译)
# BuildKit cache mount 缓存 GOMODCACHE + GOCACHE，避免每次构建从零编译整个依赖树
# （COPY . . 之后层缓存必失效，没有 cache mount 时 gin/gorm/go-redis 等全部重编，
#   目标机小配置上要好几分钟；对齐 server_rust/Dockerfile 的既有做法）
# 构建需 BuildKit：DOCKER_BUILDKIT=1 docker build ...（Jenkins/新版 docker 默认开）
# ============================================================
FROM golang:1.27.5-alpine AS builder

WORKDIR /app

# 先拷依赖清单，利用层缓存（依赖不变则不重新下载）
COPY go.mod go.sum ./
RUN --mount=type=cache,target=/go/pkg/mod \
    go mod download

COPY . .

# 静态二进制，去符号表减小体积
RUN --mount=type=cache,target=/go/pkg/mod \
    --mount=type=cache,target=/root/.cache/go-build \
    CGO_ENABLED=0 GOOS=linux GOARCH=amd64 go build \
    -ldflags="-s -w" \
    -o qadmin_go ./cmd/server

# ============================================================
# Stage 2: runtime (alpine, 仅需 CA 证书 + 时区 + curl 健康检查)
# ============================================================
FROM alpine:3.20

RUN apk add --no-cache ca-certificates tzdata curl

WORKDIR /app

COPY --from=builder /app/qadmin_go ./qadmin_go
COPY docker-entrypoint.sh ./docker-entrypoint.sh

# 容器内数据目录：日志 + 上传（与 nest 对齐，宿主机挂载到此）
RUN chmod +x docker-entrypoint.sh && mkdir -p /app/data/logs /app/data/uploads

ENV TZ=UTC

# 生产 9722；config/config.${APP_ENV}.yaml 由宿主机挂载到 /app/config（含密钥，不进镜像）
EXPOSE 9722

# 靠 APP_ENV 选配置：docker run --env APP_ENV=production
# entrypoint 负责日志落盘（tee 双写 app.log/err.log）+ copytruncate 轮转（50MB×5 gz），对齐 server/docker-entrypoint-bun.sh
ENTRYPOINT ["./docker-entrypoint.sh"]

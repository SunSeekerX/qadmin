# ============================================================
# Stage 1: 装依赖到独立 venv（便于整体拷贝到 runtime）
# ============================================================
FROM python:3.11-slim AS builder

ENV PIP_NO_CACHE_DIR=1 PIP_DISABLE_PIP_VERSION_CHECK=1

RUN python -m venv /opt/venv
ENV PATH="/opt/venv/bin:$PATH"

# 与 pyproject.toml [project].dependencies 对齐
RUN pip install \
    "fastapi>=0.115" "uvicorn[standard]>=0.34" "sqlalchemy[asyncio]>=2.0.36" \
    "asyncmy>=0.2.10" "redis>=5.2" "pydantic>=2.10" "pydantic-settings>=2.7" \
    "pyjwt>=2.10" "bcrypt>=4.2" "python-multipart>=0.0.18" "croniter>=3.0" \
    "httpx>=0.28" "openpyxl>=3.1"

# ============================================================
# Stage 2: 运行时（仅 venv + 应用代码，非 root）
# ============================================================
FROM python:3.11-slim

RUN apt-get update -qq \
    && apt-get install -y -qq --no-install-recommends tini curl \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -r -u 10001 -m app

# SERVER_PORT 同时驱动 uvicorn 监听端口与健康检查，避免硬编码导致改端口后失真；默认 9512，可被 env-file 覆盖
ENV PATH="/opt/venv/bin:$PATH" PYTHONUNBUFFERED=1 TZ=UTC APP_ENV=production SERVER_PORT=9512

COPY --from=builder /opt/venv /opt/venv

WORKDIR /app
COPY app/ ./app/
COPY docker-entrypoint.sh ./docker-entrypoint.sh

RUN chmod +x docker-entrypoint.sh && mkdir -p /app/data/uploads && chown -R app:app /app
USER app

# 生产端口由 SERVER_PORT 决定（默认 9512）；.env.production 与 server_data 共享目录由宿主机挂载（不进镜像）
EXPOSE 9512

HEALTHCHECK --interval=30s --timeout=5s --start-period=30s --retries=3 \
    CMD curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:${SERVER_PORT:-9512}/" | grep -qE '^(2|3|4)' || exit 1

# entrypoint 负责日志落盘（tee 双写 app.log/err.log）+ copytruncate 轮转（50MB×5 gz），uvicorn 启动命令内嵌其中，对齐 server_go/docker-entrypoint.sh
ENTRYPOINT ["tini", "--", "./docker-entrypoint.sh"]

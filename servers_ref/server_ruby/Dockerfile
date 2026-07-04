# ============================================================
# Stage 1: bundle install（编译 mysql2 等原生扩展，产物整体拷到 runtime）
# ============================================================
FROM ruby:3.3-slim AS builder

ENV BUNDLE_PATH=/usr/local/bundle

RUN apt-get update -qq \
    && apt-get install -y -qq --no-install-recommends \
       build-essential default-libmysqlclient-dev pkg-config \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY Gemfile Gemfile.lock ./
RUN bundle install

# ============================================================
# Stage 2: 运行时（仅 gem + 应用代码，非 root）
# ============================================================
FROM ruby:3.3-slim

ENV BUNDLE_PATH=/usr/local/bundle

# mysql2 运行时需 libmariadb3；curl 做健康检查，tini 收子进程
RUN apt-get update -qq \
    && apt-get install -y -qq --no-install-recommends libmariadb3 curl tini \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -r -u 10001 -m app

COPY --from=builder /usr/local/bundle /usr/local/bundle

WORKDIR /app
COPY . .
COPY docker-entrypoint.sh ./docker-entrypoint.sh

RUN chmod +x docker-entrypoint.sh && mkdir -p /app/data/uploads /app/data/logs /app/log /app/tmp/pids && chown -R app:app /app
USER app

# SERVER_PORT 同时驱动 puma 监听端口与健康检查；默认 10012，可被 env-file 覆盖。
# Rails 运行环境只有 development/production，APP_ENV 固定 production（环境差异全在 env-file）；
# 生产另需 SECRET_KEY_BASE（Rails 要求，openssl rand -hex 64），经 env-file 注入
ENV TZ=UTC APP_ENV=production SERVER_PORT=10012 UPLOAD_PATH=/app/data/uploads

EXPOSE 10012

# 无根路由，兜底路由返回 404 JSON；有 HTTP 响应即视为进程存活
HEALTHCHECK --interval=30s --timeout=5s --start-period=30s --retries=3 \
    CMD curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:${SERVER_PORT:-10012}/" | grep -qE '^(2|3|4)' || exit 1

# entrypoint 负责日志落盘（tee 双写 app.log/err.log）+ copytruncate 轮转（50MB×5 gz），bundle exec puma 启动内嵌其中，对齐 server_go/docker-entrypoint.sh
ENTRYPOINT ["tini", "--", "./docker-entrypoint.sh"]

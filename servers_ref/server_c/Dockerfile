# ============================================================
# Stage 1: 编译原生二进制（工具链与 Dockerfile.dev 一致）
# ============================================================
FROM debian:bookworm-slim AS builder

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends \
      build-essential cmake pkg-config git ca-certificates \
      libmicrohttpd-dev libhiredis-dev default-libmysqlclient-dev libcjson-dev libcurl4-openssl-dev \
      libjansson-dev libssl-dev \
    && rm -rf /var/lib/apt/lists/*

# libjwt（HS256，依赖 jansson + openssl）源码编译安装（与 Dockerfile.dev 同版本）
RUN git clone --depth 1 --branch v1.17.0 https://github.com/benmcollins/libjwt.git /tmp/libjwt \
    && cmake -S /tmp/libjwt -B /tmp/libjwt/build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build /tmp/libjwt/build --target install \
    && rm -rf /tmp/libjwt && ldconfig

# libbcrypt（静态库 bcrypt.a，直接链进二进制，runtime 无需携带）
RUN git clone --depth 1 https://github.com/rg3/libbcrypt.git /tmp/libbcrypt \
    && make -C /tmp/libbcrypt \
    && mkdir -p /usr/local/include/bcrypt \
    && cp /tmp/libbcrypt/bcrypt.h /usr/local/include/ \
    && cp /tmp/libbcrypt/bcrypt.h /usr/local/include/bcrypt/bcrypt.h \
    && cp /tmp/libbcrypt/bcrypt.a /usr/local/lib/libbcrypt.a \
    && rm -rf /tmp/libbcrypt && ldconfig

WORKDIR /src
COPY . .
# 先 clean：源码包/上下文可能带宿主机残留 .o，跨环境链接必炸
RUN make clean && make all

# ============================================================
# Stage 2: 运行时（仅运行时库 + 二进制，非 root）
# ============================================================
FROM debian:bookworm-slim

RUN apt-get update -qq \
    && apt-get install -y -qq --no-install-recommends \
       tini curl ca-certificates \
       libmicrohttpd12 libhiredis0.14 libmariadb3 libcjson1 libjansson4 libssl3 libcurl4 \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -r -u 10001 -m app

# libjwt 为源码安装、无 apt 运行时包，从 builder 拷 /usr/local/lib
COPY --from=builder /usr/local/lib/ /usr/local/lib/

WORKDIR /app
COPY --from=builder /src/build/qadmin_c ./qadmin_c
# 构建期兜底：动态库缺失/版本不匹配直接 fail 构建，不留到运行期
RUN ldconfig && (ldd ./qadmin_c | grep 'not found' && exit 1 || true)

COPY docker-entrypoint.sh ./docker-entrypoint.sh
RUN chmod +x docker-entrypoint.sh && mkdir -p /app/data/uploads /app/data/logs && chown -R app:app /app
USER app

# SERVER_PORT 同时驱动监听端口与健康检查；默认 10312，可被 env-file 覆盖。
# 其余配置（JWT_SECRET/DB_*/REDIS_* 等）由 --env-file 注入，关键项缺失 env.c fail-fast
ENV TZ=UTC APP_ENV=production SERVER_PORT=10312 UPLOAD_PATH=/app/data/uploads

EXPOSE 10312

# 无根路由，未匹配路径返回 404 JSON；有 HTTP 响应即视为进程存活
HEALTHCHECK --interval=30s --timeout=5s --start-period=15s --retries=3 \
    CMD curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:${SERVER_PORT:-10312}/" | grep -qE '^(2|3|4)' || exit 1

# entrypoint 负责日志落盘（tee 双写 app.log/err.log）+ copytruncate 轮转（50MB×5 gz），/app/qadmin_c 启动内嵌其中，对齐 server_go/docker-entrypoint.sh
ENTRYPOINT ["tini", "--", "./docker-entrypoint.sh"]

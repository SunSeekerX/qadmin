# ============================================================
# Stage 1: drogon 官方镜像内 Release 构建（工具链与 Dockerfile.dev 一致）
# ============================================================
FROM drogonframework/drogon:latest AS builder

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update -qq \
    && apt-get install -y -qq --no-install-recommends git ca-certificates autoconf automake libtool autoconf-archive gettext pkg-config libcjson-dev libcurl4-openssl-dev libhiredis-dev default-libmysqlclient-dev \
    && rm -rf /var/lib/apt/lists/*

# jwt-cpp（header-only）
RUN git clone --depth 1 https://github.com/Thalhammer/jwt-cpp.git /tmp/jwt-cpp \
    && cmake -S /tmp/jwt-cpp -B /tmp/jwt-cpp/build -DJWT_BUILD_EXAMPLES=OFF -DJWT_DISABLE_PICOJSON=OFF \
    && cmake --install /tmp/jwt-cpp/build \
    && rm -rf /tmp/jwt-cpp

# libbcrypt（crypt_blowfish，标准 $2a/$2b，与 bcryptjs 互验）
RUN git clone --depth 1 https://github.com/trusch/libbcrypt.git /tmp/libbcrypt \
    && cmake -S /tmp/libbcrypt -B /tmp/libbcrypt/build \
    && cmake --build /tmp/libbcrypt/build --target install \
    && ldconfig \
    && rm -rf /tmp/libbcrypt

# libxls（解析老式 .xls OLE2/BIFF8 导入，BSD）
RUN git clone --depth 1 https://github.com/libxls/libxls.git /tmp/libxls \
    && cd /tmp/libxls \
    && ./autogen.sh \
    && ./configure --prefix=/usr/local \
    && make -j \
    && make install \
    && ldconfig \
    && rm -rf /tmp/libxls

WORKDIR /src
COPY . .
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j

# 收集二进制的全部非 glibc 动态依赖（drogon/trantor/bcrypt/xls 在 /usr/local，apt 库包名随基镜像版本浮动，逐个列包名脆弱）；
# glibc 族排除：runtime 基镜像自带，跨版本覆盖反而危险
RUN mkdir -p /deps \
    && ldd build/qadmin_cpp | awk '$3 ~ /^\// {print $3}' | sort -u \
       | grep -vE '/lib(c|m|dl|rt|pthread|resolv|nsl|util)\.so|ld-linux' \
       | xargs -I{} cp --parents -L {} /deps/

# ============================================================
# Stage 2: 运行时（ubuntu + 依赖库拷贝，非 root）
# 注：runtime 须与 drogon 基镜像同族且 glibc 不老于它（当前均为 ubuntu 24.04）；
#     若将来 drogon 镜像升级导致 glibc 不匹配，下方 ldd 兜底会在构建期失败，届时对齐版本即可
# ============================================================
FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

# libmariadb3 除动态库外还带 dlopen 的认证插件目录（caching_sha2 等），ldd 收集不到，必须 apt 装
RUN apt-get update -qq \
    && apt-get install -y -qq --no-install-recommends tini curl ca-certificates tzdata libmariadb3 \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -r -u 10001 -m app

COPY --from=builder /deps/ /
WORKDIR /app
COPY --from=builder /src/build/qadmin_cpp ./qadmin_cpp
# 构建期兜底：动态库缺失/glibc 版本不匹配直接 fail 构建，不留到运行期
RUN ldconfig && (ldd ./qadmin_cpp | grep 'not found' && exit 1 || true)

COPY docker-entrypoint.sh ./docker-entrypoint.sh
RUN chmod +x docker-entrypoint.sh && mkdir -p /app/data/uploads /app/data/logs && chown -R app:app /app
USER app

# SERVER_PORT 同时驱动监听端口与健康检查；默认 10212，可被 env-file 覆盖。
# 其余配置（JWT_SECRET/DB_*/REDIS_* 等）由 --env-file 注入（main.cc 从环境变量装配，config.json 不参与）
ENV TZ=UTC APP_ENV=production SERVER_PORT=10212 UPLOAD_PATH=/app/data/uploads

EXPOSE 10212

# 无根路由，未匹配路径返回 404；有 HTTP 响应即视为进程存活
HEALTHCHECK --interval=30s --timeout=5s --start-period=15s --retries=3 \
    CMD curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:${SERVER_PORT:-10212}/" | grep -qE '^(2|3|4)' || exit 1

# entrypoint 负责日志落盘（tee 双写 app.log/err.log）+ copytruncate 轮转（50MB×5 gz），/app/qadmin_cpp 启动内嵌其中，对齐 server_go/docker-entrypoint.sh
ENTRYPOINT ["tini", "--", "./docker-entrypoint.sh"]

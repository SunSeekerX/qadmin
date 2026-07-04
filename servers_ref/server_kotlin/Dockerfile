# ============================================================
# Stage 1: Gradle 构建 bootJar（用仓库 gradlew wrapper，先拉依赖利用缓存）
# ============================================================
FROM eclipse-temurin:21-jdk AS build
WORKDIR /app
COPY gradlew settings.gradle.kts build.gradle.kts gradle.properties ./
COPY gradle/ ./gradle/
RUN chmod +x gradlew && ./gradlew --no-daemon dependencies >/dev/null 2>&1 || true
COPY src/ ./src/
RUN ./gradlew --no-daemon clean bootJar -x test

# ============================================================
# Stage 2: 运行时（temurin JRE，非 root）
# ============================================================
FROM eclipse-temurin:21-jre
RUN apt-get update -qq \
    && apt-get install -y -qq --no-install-recommends tini curl \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -r -u 10001 -m app
WORKDIR /app
COPY --from=build /app/build/libs/qadmin_kotlin.jar app.jar
COPY docker-entrypoint.sh ./docker-entrypoint.sh
RUN chmod +x docker-entrypoint.sh && mkdir -p /app/data/uploads && chown -R app:app /app
USER app

# TZ=UTC：服务器进程恒 UTC（业务时区仅显示边界，见根 CLAUDE.md），修正原 Dockerfile 的 Asia/Shanghai
# SERVER_PORT 同时驱动应用监听端口（application.yml ${SERVER_PORT:9311}）与健康检查；默认钉 9312 与 .env.production.example 对齐
ENV TZ=UTC APP_ENV=production SERVER_PORT=9312 JAVA_OPTS="-XX:MaxRAMPercentage=75"

# 生产端口由 SERVER_PORT 决定（默认 9312）；.env.production 由宿主机挂载/注入
EXPOSE 9312

HEALTHCHECK --interval=30s --timeout=5s --start-period=60s --retries=3 \
    CMD curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:${SERVER_PORT:-9312}/" | grep -qE '^(2|3|4)' || exit 1

# entrypoint 负责日志落盘（tee 双写 app.log/err.log）+ copytruncate 轮转（50MB×5 gz），java $JAVA_OPTS -jar app.jar 内嵌其中，对齐 server_go/docker-entrypoint.sh
ENTRYPOINT ["tini", "--", "./docker-entrypoint.sh"]

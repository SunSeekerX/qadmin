# ============================================================
# Stage 1: Maven 构建 fat jar（先拉依赖利用层缓存）
# ============================================================
FROM maven:3.9-eclipse-temurin-21 AS build
WORKDIR /app
COPY pom.xml ./
RUN mvn -q -B dependency:go-offline
COPY src/ ./src/
RUN mvn -q -B -DskipTests clean package

# ============================================================
# Stage 2: 运行时（temurin JRE，非 root）
# ============================================================
FROM eclipse-temurin:21-jre
RUN apt-get update -qq \
    && apt-get install -y -qq --no-install-recommends tini curl \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -r -u 10001 -m app
WORKDIR /app
COPY --from=build /app/target/qadmin-server-java.jar app.jar
COPY docker-entrypoint.sh ./docker-entrypoint.sh
RUN chmod +x docker-entrypoint.sh && mkdir -p /app/data/uploads && chown -R app:app /app
USER app

# SERVER_PORT 同时驱动应用监听端口（application-production.yml ${SERVER_PORT:9412}）与健康检查；生产默认 9412
ENV TZ=UTC APP_ENV=production SERVER_PORT=9412 JAVA_OPTS="-XX:MaxRAMPercentage=75"

# 生产端口由 SERVER_PORT 决定（默认 9412）；.env.production 由宿主机 --env-file 注入
EXPOSE 9412

HEALTHCHECK --interval=30s --timeout=5s --start-period=60s --retries=3 \
    CMD curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:${SERVER_PORT:-9412}/" | grep -qE '^(2|3|4)' || exit 1

# entrypoint 负责日志落盘（tee 双写 app.log/err.log）+ copytruncate 轮转（50MB×5 gz），java $JAVA_OPTS -jar app.jar 内嵌其中，对齐 server_go/docker-entrypoint.sh
ENTRYPOINT ["tini", "--", "./docker-entrypoint.sh"]

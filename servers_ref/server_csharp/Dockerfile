# ============================================================
# Stage 1: dotnet publish（framework-dependent，不开 AOT，见项目决策）
# ============================================================
FROM mcr.microsoft.com/dotnet/sdk:10.0 AS build
WORKDIR /src
COPY qadmin_server.csproj ./
RUN dotnet restore
COPY . .
RUN dotnet publish -c Release -o /app/out --no-restore

# ============================================================
# Stage 2: 运行时（aspnet，非 root，Invariant 全球化免 ICU）
# ============================================================
FROM mcr.microsoft.com/dotnet/aspnet:10.0
RUN apt-get update -qq \
    && apt-get install -y -qq --no-install-recommends curl tini \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -r -u 10001 -m app
WORKDIR /app
COPY --from=build /app/out ./
COPY docker-entrypoint.sh ./docker-entrypoint.sh
RUN chmod +x docker-entrypoint.sh && mkdir -p /app/data/uploads && chown -R app:app /app
USER app

# App__Port 同时驱动 Kestrel 监听端口（Program.cs 读 cfg.App.Port）与健康检查；默认 9612，可被环境变量覆盖
# 注意：改端口请用 App__Port 环境变量（健康检查据此探测）；仅改挂载的 appsettings 端口而不设 App__Port 会导致探测端口不一致
ENV TZ=UTC APP_ENV=Production App__Port=9612 \
    DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 \
    DOTNET_CLI_TELEMETRY_OPTOUT=1

# 生产端口由 App__Port 决定（默认 9612）；appsettings.Production.json 由宿主机挂载，连接串可用 Db__/Redis__ 环境变量覆盖
EXPOSE 9612

HEALTHCHECK --interval=30s --timeout=5s --start-period=30s --retries=3 \
    CMD curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:${App__Port:-9612}/" | grep -qE '^(2|3|4)' || exit 1

# entrypoint 负责日志落盘（tee 双写 app.log/err.log）+ copytruncate 轮转（50MB×5 gz），dotnet qadmin_server.dll 内嵌其中，对齐 server_go/docker-entrypoint.sh
ENTRYPOINT ["tini", "--", "./docker-entrypoint.sh"]

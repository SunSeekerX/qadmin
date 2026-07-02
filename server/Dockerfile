# ============================================================
# Stage 1: install deps + build
# ============================================================
# bun 装依赖（与 Dockerfile.bun 一致）；构建用 tsc + tsc-alias，运行时为 node + PM2
FROM oven/bun:1.3.14-alpine AS builder

RUN apk add --no-cache python3 make g++ nodejs npm

WORKDIR /app

# bun.lock 由开发者本地 bun install 生成并提交到仓库
COPY package.json bun.lock ./
RUN bun install --frozen-lockfile

COPY tsconfig.json tsconfig.build.json nest-cli.json ./
COPY src/ src/

# nest-cli 默认 builder 是 swc，node 镜像必须显式 -b tsc；
# tsc-alias 解析 src/* 路径别名为相对路径，绝不能漏
RUN bunx nest build -b tsc && bunx tsc-alias

# 重装仅生产依赖（替代 pnpm prune --prod）
# 必须先删 node_modules：bun install --production 只是不装 dev 依赖，不会删除已存在的
# --omit=peer：不自动装传递 peerDependencies（typescript 等纯类型 peer），运行时需要的 peer 都已显式声明
RUN rm -rf node_modules && bun install --omit=dev --omit=peer --frozen-lockfile

# --omit 钻不动 optional-peer 链的残留（typeorm 可选 peer ts-node → peer @swc/core），纯构建期工具，显式删除
RUN rm -rf node_modules/ts-node node_modules/@swc/core node_modules/@swc/core-linux-x64-musl node_modules/@swc/core-linux-x64-gnu node_modules/@swc/cli
RUN find node_modules \( \
        -name "*.md" -o -name "*.ts" ! -name "*.d.ts" \
        -o -name "LICENSE*" -o -name "README*" -o -name "CHANGELOG*" \
        -o -name ".eslintrc*" -o -name ".prettierrc*" -o -name ".npmignore" \
        -o -type d \( -name "__tests__" -o -name "test" -o -name "tests" -o -name "docs" -o -name "example" -o -name "examples" -o -name ".github" \) \
    \) -exec rm -rf {} + 2>/dev/null || true

# ============================================================
# Stage 2: production runtime
# ============================================================
# 钉精确版本保证 Node ≥24：undici@8 的 engines 下限只是 22.19，但全局 fetch（Node 内置 undici）+ npm undici@8 Agent 当 dispatcher 时，
# 内置版本必须 ≥7（新 handler 接口 onRequestStart）；Node 22 内置 undici 6 会抛 UND_ERR_INVALID_ARG 导致所有出站请求失败（2026-06-12 生产事故）
FROM node:24.16.0-alpine

RUN npm install -g pm2@6.0.14 \
    && pm2 install pm2-logrotate@3.0.0 \
    && pm2 set pm2-logrotate:max_size 50M \
    && pm2 set pm2-logrotate:retain 5 \
    && pm2 set pm2-logrotate:compress true \
    && pm2 set pm2-logrotate:workerInterval 30 \
    && pm2 kill \
    && apk add --no-cache tini curl procps

WORKDIR /app

COPY --from=builder /app/dist ./dist
COPY --from=builder /app/node_modules ./node_modules
COPY --from=builder /app/package.json ./

# 管理面板前端：独立 web 目录(与运行时 public/upload 解耦)
# 未打包前端时 web/ 仅含 .gitkeep，main.ts 因无 web/index.html 自动只跑 API
COPY web/ ./web/

COPY ecosystem.config.js ./
COPY docker-entrypoint.sh ./
RUN chmod +x docker-entrypoint.sh \
    && mkdir -p data/logs data/uploads

ENV NODE_ENV=production TZ=UTC LANG=C.UTF-8

# SERVER_PORT=3100，纯 API 镜像（前端 server_admin_ui 独立部署）
EXPOSE 3100

ENTRYPOINT ["tini", "--", "./docker-entrypoint.sh"]
CMD ["pm2-runtime", "start", "ecosystem.config.js", "--env", "production"]

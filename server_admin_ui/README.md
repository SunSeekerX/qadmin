# server_admin_ui（管理后台前端）

基于 Vue 3 + Vite + Element Plus + Pinia + UnoCSS 的管理后台前端，对接 `server/`（NestJS）等后端。

## 技术栈

| 层 | 选型 |
|----|------|
| 框架 | Vue 3 + Vite |
| UI | Element Plus |
| 状态 | Pinia |
| 样式 | UnoCSS（兼容 Tailwind 语法） |
| 请求 | 原生 fetch 封装（`src/admin/libs/request.js`，非 axios） |
| 包管理 | pnpm（锁文件 `pnpm-lock.yaml`） |

> 接口层约定：框架级接口集中在 `src/admin/libs/http_api.js`，业务模块接口就地放各自 `views/.../http_api.js`；跨端通用工具（请求/环境/后端切换等）在 `src/shared/libs/`，管理后台专用工具在 `src/admin/libs/`。

## 前置依赖

```bash
# Node 20.19+ 或 22.12+（Vite 8 要求）、pnpm
npm i -g pnpm
```

## 本地开发

```bash
cd server_admin_ui
pnpm install
pnpm dev            # vite --mode development --host，端口 80
```

- 访问 http://localhost
- 需要后端先起在 `http://localhost:3000`（`server/` 默认开发端口）
- Vite 开发代理（`vite.config.js`）：

| 前端请求前缀 | 代理到 |
|--------------|--------|
| `/dev-api` | `http://localhost:3000/api` |
| WebSocket | `ws://localhost:3000` |

> 前端 baseURL 取环境变量 `VITE_APP_BASE_API`（开发=`/dev-api`），再由代理转发到后端 `/api`。

## 环境变量

按 `--mode` 加载对应 `.env.*`：

| 文件 | 模式 | `VITE_APP_BASE_API` |
|------|------|---------------------|
| `.env.development` | development | `/dev-api` |
| `.env.test` | test | `/test-api` |
| `.env.production` | production | `/api` |

其它项：`VITE_SITE_NAME`（页面标题）、`VITE_BUILD_COMPRESS`（生产打包压缩，`gzip`/`brotli`）。构建时还会注入 `VITE_BUILD_HASH`（由 `scripts/get_build_hash.js` 生成）。

## 构建

```bash
pnpm build:prod     # 生产构建 → 产物输出到 dist/（已启用 gzip 压缩）
pnpm build:test     # 测试环境构建
pnpm build:dev      # 开发模式构建
pnpm preview        # 本地预览 dist/
```

> 构建已设 `NODE_OPTIONS=--max-old-space-size=4096`，避免大项目 OOM。

## 部署

前端是纯静态产物，把 `dist/` 部署到 Nginx 静态根，由 Nginx 反代 API 到后端。完整配置见项目根 `nginx.conf.example`（已接通全部后端前缀 + WebSocket）。关键点：

- 默认后端 NestJS：`/api` → `127.0.0.1:3100`，另需反代 `/upload`、`/swagger-ui`、`/ws`。
- 多后端切换：前端 backend-switcher 按各后端独立前缀路由（`/api-go` `/api-rust` `/api-php` `/api-py` `/api-java` `/api-kotlin` `/api-cs`），生产 Nginx 需把这些前缀分别反代到对应后端端口（端口表见 `nginx.conf.example` 头部注释）。只部署 NestJS 时删掉这些前缀段即可。

## 速查

| 项 | 开发 | 生产 |
|----|------|------|
| 启动 | `pnpm dev`（:80） | Nginx 托管 `dist/` |
| API 前缀 | `/dev-api` → 后端 `/api` | `/api` → 后端 `/api` |
| 构建命令 | — | `pnpm build:prod` |
| 产物目录 | — | `dist/` |

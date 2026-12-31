# server_admin_ui（管理后台前端）

同一 Vite 工程包含管理后台与对外前台两个入口，基于 Vue 3、Pinia 和 UnoCSS。管理后台使用 Element Plus，对外前台使用自身组件，不依赖 Element Plus；两端的登录、后端选择和路由分别维护。

## 目录与归属

| 路径 | 职责 |
| --- | --- |
| `admin.html`、`src/admin/main.js` | 管理后台入口，页面路由为 `/admin/*` |
| `index.html`、`src/client/main.js` | 对外前台入口，首页 `/` 与示例业务 `/isay` |
| `src/admin/views/system/` | 用户、角色、权限等系统页面；用户选择器等系统实体组件保留在 `system/components/` |
| `src/admin/views/monitor/`、`infra/`、`tool/` | 监控、基础设施及开发工具页面，保留代码生成器 |
| `src/admin/views/biz/isay/`、`nav/`、`proxy_pool/` | 业务示例；业务接口、状态、规则与专属组件保留在各自目录 |
| `src/admin/components/`、`src/admin/libs/` | 管理端共用 UI 与工具；表格弹层宿主及状态逻辑归此层 |
| `src/admin/router/`、`store/`、`layout/`、`directive/`、`assets/` | 管理后台路由、状态、布局、指令及样式资源 |
| `src/client/biz/`、`components/`、`libs/`、`theme/`、`i18n/` | 对外前台业务及其独立界面能力 |
| `src/shared/libs/`、`styles/`、`fonts/` | 两端实际共用的无业务归属能力；不反向依赖 admin/client 页面 |
| `scripts/` | 构建、构建标识及定向源码扫描脚本 |
| `public/`、`html/` | 原样发布的静态文件及保留的独立 HTML 辅助页面 |

`table_popper_host.vue` 与 `libs/table_popper.js` 被 system、monitor、infra 和 biz 共用，已移出 `views/biz/`。`admin_tab_page.vue`、`side_tab_nav.vue` 当前只服务代理池，保留在 `views/biz/proxy_pool/components/`，不因组件名字通用就提升为跨域共享。`components/save_fab.vue` 保留项目约定的后台长表单保存能力；`libs/use_confirm.js` 保留已有确认工具，当前没有页面接入，不为迁移增加新调用。

动态菜单的 `component` 仍按 `src/admin/views/` 相对路径匹配，例如 `system/user/index`、`biz/proxy_pool/index`，不随通用组件搬迁更改菜单、URL 或权限。公共组件不再混入动态页面目录；各业务的 `http_api.js` 仍就地维护。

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
# 沿用已配置的 Windows Node.js LTS 与 pnpm
node --version
pnpm --version
```

## 本地开发

```bash
cd server_admin_ui
pnpm install --frozen-lockfile
pnpm dev            # 端口 80，按 r 或 Enter 重编，显示快照已就绪后按 F5
pnpm dev:watch      # 沿用原 Vite 热更新
pnpm dev:nohmr      # 关闭 HMR，仍从源码加载页面
```

- 手动模式每个终端单独保存快照，构建失败仍可访问旧页面。端口冲突时保留原服务，释放端口后按 r 重试。
- 管理后台访问 http://localhost/admin，对外前台访问 http://localhost
- 新浏览器默认选择 Go 后端，需由 `server_go/` 提供 `http://localhost:9721`；已保存的后端选择继续保留。切换到 NestJS 时使用 `http://localhost:3000`。
- Vite 开发代理（`vite.config.js`）：

| 前端请求前缀 | 代理到 |
|--------------|--------|
| `/api-go`（默认） | `http://localhost:9721`，保留前缀 |
| `/dev-api`（NestJS） | `http://localhost:3000/api` |
| `/ws-go` | Go WebSocket 服务，见 `vite.config.js` |
| `/ws` | `ws://localhost:3000` |

> `VITE_APP_BASE_API` 配置的是 NestJS 候选路径；实际请求前缀由 `src/shared/libs/backend_config.js` 的后端选择决定。管理端与对外前台分别保存选择，不互相覆盖。

## 环境变量

按 `--mode` 加载对应 `.env.*`：

| 文件 | 模式 | `VITE_APP_BASE_API` |
|------|------|---------------------|
| `.env.development` | development | `/dev-api` |
| `.env.test` | test | `/test-api` |
| `.env.production` | production | `/api` |

其它项：`VITE_SITE_NAME`（页面标题）、`VITE_BUILD_COMPRESS`（生产打包压缩，`gzip`/`brotli`）。构建时还会注入 `VITE_BUILD_HASH`（由 `scripts/get_build_hash.js` 生成）。Vite 的环境目录、项目根、SVG 目录、UnoCSS 配置和自动导入输出均按 `vite.config.js` 所在目录定位，不依赖调用者的工作目录。

## 构建

```bash
pnpm build:prod     # 生产构建 → 产物输出到 dist/（已启用 gzip 压缩）
pnpm build:test     # 测试环境构建
pnpm build:dev      # 开发模式构建
pnpm preview        # 本地预览 dist/
pnpm lint:check     # 只检查，不自动修改文件
```

> 构建已设 `NODE_OPTIONS=--max-old-space-size=4096`，避免大项目 OOM。

也可在仓库根运行 `node server_admin_ui/scripts/build.js production`，脚本固定以 `server_admin_ui/` 为 Vite 工作目录，使用当前 Node 与已安装的本地 Vite。依赖缺失时明确停止，不通过 npx 临时下载其他版本。`dist/` 同时包含 `admin.html`、`index.html` 和 `build-info.txt`；构建不会升版、发布或执行部署。

自动生成的 `src/auto-imports.d.ts`、`.eslintrc-auto-import.json` 都留在前端工程内并已忽略；`pnpm lint` 仍是既有自动修复入口，验证目录整理时使用 `pnpm lint:check`。表格扫描脚本默认只扫描管理端：在任意工作目录执行 `node <项目>/server_admin_ui/scripts/scan_table_popper_compliance.js`，可追加相对前端根的子目录限制范围。

## 部署

前端是纯静态产物，把 `dist/` 部署到 Nginx 静态根，由 Nginx 反代 API 到后端。完整配置见项目根 `nginx.conf.example`（已接通全部后端前缀 + WebSocket）。关键点：

- 默认后端 Go：`/api-go` → `127.0.0.1:9722`。NestJS 兼容入口为 `/api` → `127.0.0.1:3100`，其上传、文档和 WebSocket 路径继续按 Nginx 配置转发。
- 多后端切换：前端 backend-switcher 按各后端独立前缀路由（`/api-go` `/api-rust` `/api-php` `/api-py` `/api-java` `/api-kotlin` `/api-cs`），生产 Nginx 需把这些前缀分别反代到对应后端端口（端口表见 `nginx.conf.example` 头部注释）。只部署 NestJS 时删掉这些前缀段即可。

## 速查

| 项 | 开发 | 生产 |
|----|------|------|
| 启动 | `pnpm dev`（:80） | Nginx 托管 `dist/` |
| 默认 API 前缀 | `/api-go` → Go `:9721` | `/api-go` → Go `:9722` |
| 构建命令 | — | `pnpm build:prod` |
| 产物目录 | — | `dist/` |

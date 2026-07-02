# qadmin

qadmin 是一套通用后台管理底座，采用「多语言同构后端 + 管理前端」的 monorepo 结构：管理基座（system / login / monitor）提供多套语言实现，**共享同一 MySQL + Redis，可同时运行**；前端基于 Vue 3 + Element Plus，通过 Nginx 把 `/api`（及各后端 `/api-<lang>` 前缀）反代到对应后端。

---

## 子项目总览（Monorepo）

本仓库是「多语言同构后端 + 管理前端」的 monorepo。多套后端是同一套管理基座（system / login / monitor）的不同语言实现，**共享同一 MySQL + Redis，可同时运行**（各后端监听独立端口 + 独立 `/api-<lang>` 前缀，见下方端口表）；前端通过 Nginx 按前缀反代到对应后端。

| 目录 | 角色 | 技术栈 | 部署文档 |
|------|------|--------|----------|
| `server/` | NestJS 后端（生产主力） | NestJS 11 + TypeORM + MySQL + Redis + Bull | [server/README.md](./server/README.md) |
| `server_go/` | Go 同构基座 | Gin + GORM + go-redis + viper（Atlas 迁移） | [server_go/README.md](./server_go/README.md) |
| `server_rust/` | Rust 同构基座 | Axum 0.8 + SeaORM + fred + Tokio | [server_rust/README.md](./server_rust/README.md) |
| `server_admin_ui/` | 管理后台前端 | Vue 3 + Vite + Element Plus + Pinia + UnoCSS | [server_admin_ui/README.md](./server_admin_ui/README.md) |
| `servers_ref/server_py/` | Python 参考实现（降权） | FastAPI + SQLAlchemy + redis-py | [servers_ref/server_py/README.md](./servers_ref/server_py/README.md) |
| `servers_ref/server_php/` | PHP 参考实现（全量对齐 NestJS） | Webman(Workerman) + illuminate/database + redis(predis) | [servers_ref/server_php/README.md](./servers_ref/server_php/README.md) |
| `servers_ref/server_java/` | Java 参考实现（全量对齐 NestJS） | Spring Boot + MyBatis-Plus + MySQL + Redis | [servers_ref/server_java/README.md](./servers_ref/server_java/README.md) |
| `servers_ref/server_kotlin/` | Kotlin 参考实现（部署上接管全部 cron） | Spring Boot + MyBatis-Plus + MySQL + Redis | [servers_ref/server_kotlin/README.md](./servers_ref/server_kotlin/README.md) |
| `servers_ref/server_csharp/` | C# 参考实现（对齐 NestJS） | .NET 10 + SqlSugar + MySQL + Redis | [servers_ref/server_csharp/README.md](./servers_ref/server_csharp/README.md) |

> 优先级低于 `server/`（主力）和 `server_go/`、`server_rust/`（同构基座）的参考实现统一收纳在 `servers_ref/` 下：`server_py`、`server_php`、`server_java`、`server_kotlin`、`server_csharp`。

**快速上手**：在仓库根 `npm run setup` 一键起 MySQL + Redis + ClickHouse 并灌种子、建 CH 表（跨平台，仅需 Node + Docker；命令清单见 `server/README.md`）→ 起任一后端 → `server_admin_ui` 执行 `pnpm dev`。各后端 API 前缀与开发端口（启动命令见各自 README）：

| 后端 | 前缀 | 开发端口 | 后端 | 前缀 | 开发端口 |
|------|------|---------|------|------|---------|
| NestJS | `/api` | 3000 | C# | `/api-cs` | 9611 |
| Go | `/api-go` | 9711 | Kotlin | `/api-kotlin` | 9311 |
| Rust | `/api-rust` | 9811 | Java | `/api-java` | 9411 |
| Python | `/api-py` | 9511 | PHP | `/api-php` | 9911 |

---

## 安全

> 本节为开源发布与生产部署前的安全须知。

### 默认超管口令

种子库内置超管账号 **admin / admin123**（仅供开发演示）。**部署后必须立即登录后台修改该口令**，否则任何拿到种子或仓库的人都可凭默认口令直登超管。

### 多后端安全成熟度差异

本仓库为多语言同构后端，安全护栏成熟度不一致，发布/选型前务必区分：

- **NestJS（`server/`）** 是唯一真值源，授权护栏最完整。
- **Go（`server_go/`）、Rust（`server_rust/`）** 为同构基座，紧跟 NestJS。
- **`servers_ref/` 下的参考实现**（Python / PHP / Java / Kotlin / C#）为降权参考，**安全护栏可能未完整移植真值源的逻辑**（如超管账号/角色保护、权限缓存失效、敏感字段出参打码、日志脱敏等）。**生产前须逐项核对补齐安全护栏，未完成移植前禁止直接用于生产。**

### 部署前安全清单

- **设置环境密钥**：JWT 密钥、字段加密 key 等必须由部署方通过环境变量提供，**勿沿用仓库提交的 dev 默认值**（这些值对仓库读者公开，等同泄漏）。
- **关闭 swagger**：生产环境关闭 API 文档（`IS_OPEN_DOC=false`）；演示环境可开放（`IS_OPEN_DOC=true` + `IS_DEMO_ENV=true`）。
- **关闭 DB synchronize**：生产环境关闭 TypeORM `DB_SYNCHRONIZE`（及各后端等价的启动期 DDL 同步），表结构由人工迁移管理。
- **运行依赖审计**：部署时按各栈重扫依赖漏洞（`npm audit` / `govulncheck` / `cargo audit` / `pip-audit` / `composer audit` / `dotnet list --vulnerable` 等）。
- **收紧 CORS**：把通配 Origin 改为显式 allowlist，避免反射任意 Origin 叠加凭据。

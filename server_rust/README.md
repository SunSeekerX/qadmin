# server_rust

系统管理后台基座 Rust 版。Axum 0.8 + SeaORM + fred.rs + Tokio。

模块目录与 Go 基础/业务划分一致：`mod_base_*` 承载租户、通知、短信、邮件、社交登录、敏感词、文件、API日志、代码生成和WebSocket等通用能力；`mod_system`、`mod_monitor` 保持原有基础职责。`mod_biz_nav`、`mod_biz_isay`、`mod_biz_proxy_pool` 保留为业务示例，应用装配位于 `crates/app`。目录和 crate 包名调整不改变接口、权限、表名或 Redis 契约。

当前开发口径已经固定：

- Rust 保持单进程 worker，不做 PM2/多进程 fork
- NestJS 和 Rust 可以同时运行，分别监听各自端口
- 两边共享同一套 MySQL + Redis
- 两边都会注册到 Redis `qadmin:workers`，监控视角下同时作为 worker 存在
- worker 标识优先使用 `HOSTNAME`，Windows 原生开发时回退到 `COMPUTERNAME`

## 环境准备

### 1. 安装 Rust 工具链

**Debian / Ubuntu / WSL Ubuntu**

```bash
sudo apt update && sudo apt install -y build-essential pkg-config libssl-dev
curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh
source "$HOME/.cargo/env"
```

**macOS**

```bash
xcode-select --install
brew install openssl pkg-config
curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh
source "$HOME/.cargo/env"
```

**Windows**

当前主文档路径仍按 WSL 开发说明维护；同时，仓库里已经包含部分 Windows 原生兼容处理（如 `justfile` 的 `powershell.exe`、worker hostname 的 `COMPUTERNAME` 回退）。

如果你走 WSL，按下面步骤准备：

```powershell
# 安装 WSL（管理员 PowerShell）
wsl --install
```

WSL 安装完成后，进入 WSL 终端，按上面 Linux / WSL 步骤操作。

验证安装：

```bash
rustc --version
cargo --version
```

### 2. 安装开发工具

```bash
cargo install just cargo-watch
```

## 环境变量

仓库追踪 `.env.example`（模板）与 `.env.development`（本地开发默认值，连本地 dev 栈、无真实凭证，开箱即用）。生产文件 `.env.production` / `.env.production_hk` 含真实凭证，已被 `.gitignore` 忽略、不进仓库，**首次部署需从 `.env.example` 复制并填写**：

```bash
cp .env.example .env.production       # 生产，然后填写 JWT_SECRET、DB_*/REDIS_* 凭证等
cp .env.example .env.production_hk    # HK 生产，同上
```

按 `APP_ENV` 加载对应文件，**必须显式设置**，未设置或文件缺失时进程直接 panic：

| APP_ENV | 加载文件 | 仓库状态 | 用途 |
|---------|---------|---------|------|
| development | `.env.development` | 已提交（开发默认值，无真实凭证） | 本地开发 |
| production | `.env.production` | git 忽略，含凭证，需手工放置 | 生产环境 |
| production_hk | `.env.production_hk` | git 忽略，含凭证，需手工放置 | HK 生产环境 |

`WORKER_COUNT` 在 Rust 里只用于连接池切分，不代表会启动多个进程。Rust 运行模型固定为单进程 Tokio worker。

## 常用命令

在 `server_rust/` 目录下执行：

```bash
# 查看所有可用命令
just

# 开发：热重启（文件变化自动重编译）
just dev

# 开发：单次运行
just run

# 生产构建（release 优化）
just build

# 代码检查
just check

# 运行测试
just test
```

## 开发并行运行

- NestJS 开发端口保持 `3000`
- Rust 开发端口保持 `9811`
- 两边可以同时连接同一套开发库和 Redis
- Rust 不会像 NestJS 一样 fork 多个 worker，而是以单进程 worker 身份注册进统一 worker 列表
- 管理后台切到 Rust 时走 `/api-rust`，切到 NestJS 时走 `/dev-api`

## 生产部署

```bash
# 构建 release 二进制
just build
# 产物路径: target/release/qadmin_app

# 在 server_rust/ 下运行（当前目录需存在 .env.production，由 .env.example 复制填写）
APP_ENV=production ./target/release/qadmin_app
```

Jenkins 构建流程：
1. `cargo build --release -p qadmin_app`
2. 将 `target/release/qadmin_app` + `deploy.sh` 传输到目标机（`.env.<env>` 含凭证，不在仓库内，首次部署手动放到目标机，后续复用）
3. `deploy.sh` 用目标机上已有的 `.env.<env>` 启动
4. 容器/服务启动命令必须带 `APP_ENV=production`

## 端口

| 环境 | 端口 |
|------|------|
| development | 9811 |
| production | 9812 |
| production_hk | 9813 |

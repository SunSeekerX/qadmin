# qadmin server（NestJS 管理后台基座）

## 目录归属

通用后台能力位于 `src/modules/` 下的 system、login、monitor、infra、tool、cache、common。业务示例保留在 `src/modules_biz/{isay,nav,proxy_pool}`；代理池自身的类型、DI契约与纯函数收口在 `src/modules_biz/proxy_pool/shared`，不作为独立跨业务公共目录。`src/common`、`src/shared` 继续承载现有真正跨模块基础能力。

后端基于 NestJS 12 + TypeORM + MySQL + Redis（ioredis）+ Bull。生产以 Docker 镜像 + PM2 运行。

> 命名约定：镜像名 `qadmin_nest`（node）/ `qadmin_nest_bun`（bun），容器名 `qadmin_nest`（node/bun 替换式切换，按后端而非运行时命名；未来 Go/Rust 为 `qadmin_go` / `qadmin_rust`），PM2 应用名 `qadmin_server`；数据库开发用 `qadmin_dev`、生产用 `qadmin`（三套后端共用同一库）。

## 技术栈

| 层 | 选型 |
|----|------|
| 框架 | NestJS 12（SWC 编译） |
| ORM / DB | TypeORM + MySQL 8 |
| 缓存 / 队列 | Redis 8（ioredis）+ Bull |
| 鉴权 | JWT（Passport） |
| 文档 | Swagger（手写 `@ApiProperty`，不用 CLI 插件） |
| 本地包管理 | pnpm（锁文件 `pnpm-lock.yaml`） |
| 运行时 | Node 24 + PM2（容器内 `pm2-runtime`） |

## 前置依赖

```bash
# 本机需要：Docker（起 MySQL/Redis）、pnpm、Node.js LTS
# 可选：mysql-client（导库），命令行导入 init.sql / 迁移用
sudo apt install -y mysql-client    # macOS: brew install mysql-client
```

---

## 本地开发

> **开发命令统一在仓库根的 `npm run`**（npm 仅作入口，重建库/灌库/CH 建表等操作全在容器内跑，见 `server_data/dev_tools/`；宿主机只需 Docker + Node（跑 npm 入口），无需装 mysql-client / redis-cli / bash，三端零差异）：

| 命令 | 作用 |
|------|------|
| `npm run setup` | 首次：起 MySQL+Redis+ClickHouse + 灌种子 + 建 CH 表（出来即完整可开发态） |
| `npm run reset` | 一键干净环境：重灌 MySQL + 清空 Redis + 重建 CH 表（三者全清干净） |
| `npm run up` / `npm run down` | 起 / 停容器（up 含 ClickHouse；down 保留数据卷） |
| `npm run host_ip` | 查 WSL/Windows 互访地址（mirrored 用 localhost / NAT 给宿主机 IP；其它模式给提示） |

少用的 niche 操作直接用裸命令（**均在仓库根执行**，路径相对仓库根；不占 npm 别名，底层工具容器都在 `server_data/dev_tools/`）：

```bash
# 仅重灌种子 / 仅清 Redis / 仅建 CH 表（加 reset 清空 CH：... run --rm chc reset）
docker compose -f server_data/dev_tools/dev_tools.compose.yml run --rm mysqlc
docker compose -f server_data/dev_tools/dev_tools.compose.yml run --rm redisc
docker compose -f server_data/dev_tools/dev_tools.compose.yml run --rm chc
# 彻底清空(删数据卷，不可恢复) / 看状态 / 看日志
docker compose -f server_data/dev_tools/dev_env.compose.yml down -v
docker compose -f server_data/dev_tools/dev_env.compose.yml ps
docker compose -f server_data/dev_tools/dev_env.compose.yml logs -f
```

下面是各步的手动等价命令与连接信息。

### 1. 启动 MySQL + Redis

```bash
# 仓库根执行；等价 docker compose -f server_data/dev_tools/dev_env.compose.yml up -d（只起容器，不等就绪；灌种子的 setup 才在容器内等 MySQL 就绪）
npm run up
```

| 服务 | 映射端口 | 连接信息 |
|------|----------|----------|
| MySQL 8 | 127.0.0.1:43306 | root / 空密码，库 `qadmin_dev` |
| Redis 8 | 127.0.0.1:46379 | 无密码 |

> compose 项目名 `qadmin_dev`，数据卷 `mysql_data`。开发库名 `qadmin_dev` 与 Go / Rust 开发环境一致，三端共用。

### 2. 初始化数据库

种子 SQL 在三套后端共用的 `server_data/shared/mysql/init.sql`（见下「共用数据目录」）。**一键导入**（推荐，仓库根一条命令完成"起容器 + 灌种子"，操作在容器内跑、无需本机 mysql-client）：

```bash
# 仓库根执行；起容器 + 重建 qadmin_dev 并导入 init.sql
npm run setup
```

> 容器已起、只想重灌种子（仓库根执行）：`docker compose -f server_data/dev_tools/dev_tools.compose.yml run --rm mysqlc`

也可手动导入（在 `server/` 下，需本机 mysql-client）：

```bash
# 全量表结构 + 种子数据（菜单 / 角色 / 默认管理员 / 配置）
mysql -h127.0.0.1 -P43306 -uroot qadmin_dev < ../server_data/shared/mysql/init.sql
```

> 开发库 `.env.development` 里 `DB_SYNCHRONIZE=true`，实体表结构会在启动时自动建/补；但**菜单、权限等种子数据不会自动写**，需先导入 `init.sql`。

默认管理员（来自 `init.sql` 种子）：`admin` / `admin123`

#### 共用数据目录 `server_data/`

三套后端（NestJS / Go / Rust）共用仓库根的 `server_data/shared/`，避免各写各的：

| 子目录 | 用途 | 是否提交 |
|--------|------|----------|
| `mysql/` | 种子 SQL（`init.sql`） | 是 |
| `uploads/` | 上传文件（各端按日期分目录写入） | 否（`.keep` 占位） |
| `logs/<backend>/` | dev 文件日志，按级别分文件 | 否 |

- **上传**：三端均指向 `server_data/shared/uploads`——NestJS/Rust 读 env `UPLOAD_PATH`，Go 读 `config.*.yaml` 的 `upload_path`；生产容器内仍是 `/app/data/uploads`，挂载到宿主机共享目录 `/data/docker/qadmin/shared/uploads`（多后端共用，nginx 直接 serve）。
- **日志**：默认只打终端，落盘按需开——Go/Rust 设 `DEV_LOG=1`、NestJS 跑 `npm run dev:log`，各写 `server_data/shared/logs/{go,rust,nest}/{debug,info,warn,error}.log`（启动截断）。

### 3. 配置环境变量

仓库已带 `.env.development`，端口与上面的 compose 对齐，开箱即用。关键项：

```dotenv
SERVER_PORT=3000
API_GLOBAL_PREFIX=/api
IS_OPEN_DOC=true            # 开启 Swagger
DB_PORT=43306  DB_DATABASE=qadmin_dev  DB_USER=root  DB_PASSWORD=
DB_SYNCHRONIZE=true         # 仅开发：自动同步表结构
REDIS_PORT=46379
JWT_SECRET=                 # 开发可空（代码内有 dev 兜底），生产必填
```

### 4. 安装依赖并启动

```bash
pnpm install --frozen-lockfile
pnpm dev                    # 端口 3000，按 r 或 Enter 重编，Ctrl+C 退出
pnpm dev:log                # 手动重编并分级落盘
pnpm dev:watch              # 原自动监听模式
pnpm dev:watch:log          # 原自动监听并分级落盘
```

手动模式用 Node 启动，在独立目录执行 TypeScript 类型检查和 SWC 构建。编译失败或构建期间源码变化时，旧服务继续运行。端口被其他进程占用时保留原服务，释放端口后按 `r` 重试。原自动监听模式仍沿用 Nest CLI 的 `--exec bun`。

启动后：

| 入口 | 地址 |
|------|------|
| API | http://localhost:3000/api |
| Swagger UI | http://localhost:3000/swagger-ui |

### 停止 / 清理（仓库根执行）

```bash
docker compose -f server_data/dev_tools/dev_env.compose.yml down       # 停止
docker compose -f server_data/dev_tools/dev_env.compose.yml down -v    # 停止并删数据卷（数据不可恢复）
```

---

## 构建生产镜像

`Dockerfile` 为多阶段构建，使用 pnpm 与本地同一份锁文件安装依赖，经 `nest build -b tsc` 与 `tsc-alias` 编译后交给 Node 24 运行（PM2 + pm2-logrotate + tini）。

```bash
cd server
docker build -t qadmin_nest:latest .            # node 运行时（PM2）
docker build -f Dockerfile.bun -t qadmin_nest_bun:latest .   # bun 运行时（单实例）
```

镜像默认入口：`pm2-runtime start ecosystem.config.js --env production`。

---

## 生产部署

### 1. 准备环境文件

`.env.production` 已被 `.gitignore` 忽略，不进仓库、也不经 Jenkins 传输。**首次部署在部署机 `/data/docker/qadmin/nest/` 下手动放置一次**（之后常驻不动，改配置直接改这个文件）。从 `.env.production.example` 复制并填写：

```dotenv
SERVER_PORT=3100
APP_ENV=production
DB_HOST=...  DB_USER=qadmin  DB_PASSWORD=CHANGE_ME  DB_DATABASE=qadmin  DB_SYNCHRONIZE=false
REDIS_PASSWORD=CHANGE_ME
JWT_SECRET=CHANGE_ME_TO_RANDOM_STRING
UPLOAD_PATH=/app/data/uploads
IS_OPEN_DOC=false
```

### 2. 一键部署

`deploy.sh` 负责载入镜像 → 滚动替换容器 → 健康检查 → 失败自动回滚：

```bash
# 用法：bash deploy.sh <镜像名> <标签> <环境> <模式: image|source>
bash deploy.sh qadmin_nest 1 production image          # node 运行时
bash deploy_bun.sh qadmin_nest_bun 1 production image  # bun 运行时（容器名同为 qadmin_nest，替换式）
```

它做的事：

1. `image` 模式 `docker load`（zstd 解压）镜像；`source` 模式解包源码后 `docker build`
2. 旧容器重命名为 `*_old` 并停止（`--time=35` 优雅退出）
3. `docker run` 新容器（见下）
4. 轮询 `http://localhost:<SERVER_PORT>/api/` 健康检查，60s 内通过则删旧容器，否则**回滚到旧容器**
5. 仅保留最近 3 个镜像版本

容器启动参数（与 `deploy.sh` 一致，每后端独占子目录 + shared 共享上传）：

```bash
docker run -d --name qadmin_nest \
  --network=host --restart=unless-stopped \
  --memory=6g --stop-signal SIGTERM \
  --env-file /data/docker/qadmin/nest/.env.production \
  --env NODE_ENV=production --env APP_ENV=production --env TZ=UTC \
  -v /data/docker/qadmin/nest/logs:/app/data/logs \
  -v /data/docker/qadmin/shared/uploads:/app/data/uploads \
  qadmin_nest:1 \
  pm2-runtime start ecosystem.config.js --env production
```

> 多后端共库并行的目录分层：NestJS 独占 `/data/docker/qadmin/nest/`（`.env.production`、`logs`），上传文件落在所有后端共享的 `/data/docker/qadmin/shared/uploads`（nginx 直接 serve，切换后端不影响访问）。未来 Go/Rust 各占 `go/`、`rust/` 子目录，容器名 `qadmin_go` / `qadmin_rust`。node / bun 两种运行时共用 `nest/` 目录与容器名 `qadmin_nest`，部署时互相替换（同一时刻只跑一个）。

### 3. 停机发布顺序

开维护模式 → 等请求结束 → 停容器 → 清空 MySQL（重建库并导入 `init.sql`）→ `redis-cli FLUSHALL`（清运行态）→ 清空 ClickHouse（按 DDL 重建）→ 启动新版本 → 关维护模式。

### 4. PM2

容器内由 PM2 托管（`ecosystem.config.js`，应用名 `qadmin_server`）。日志：

| 文件 | 内容 |
|------|------|
| `data/logs/app.log` | 标准输出 |
| `data/logs/err.log` | 错误输出 |

pm2-logrotate 已配：单文件 50M、保留 5 份、压缩。

### 5. Nginx

参考 `nginx.conf.example`：前端静态走 history 模式，`/api/` 反代到后端 `/api/`，`/upload/` 反代上传目录。多后端切换前缀（`/api-go` 等）见 `nginx.conf.example` 完整示例。

```nginx
location /api/    { proxy_pass http://127.0.0.1:3100/api/; }
location /upload/ { proxy_pass http://127.0.0.1:3100/upload/; }
location /        { try_files $uri $uri/ /index.html; }
```

---

## 速查

| 项 | 开发 | 生产 |
|----|------|------|
| 服务端口 | 3000 | 3100 |
| API 前缀 | `/api` | `/api` |
| Swagger | `/swagger-ui`（开） | 关（`IS_OPEN_DOC=false`） |
| DB 同步 | `DB_SYNCHRONIZE=true` | `false`（全量 init.sql 重建） |
| 库名 | `qadmin_dev` | `qadmin` |
| 容器名 | — | `qadmin_nest`（node/bun 共用，替换式） |
| 镜像名 | — | `qadmin_nest`（node）/ `qadmin_nest_bun`（bun） |
| PM2 应用名 | — | `qadmin_server` |
| 数据目录 | — | NestJS 独占 `/data/docker/qadmin/nest`，上传共享 `/data/docker/qadmin/shared/uploads` |

## CI

`Jenkinsfile`：默认走 `MODE=source + RUNTIME=bun`，即 Jenkins 先打 `src_bundle.tar.gz`，传到目标机后由 `deploy_bun.sh` 在远端 `docker build` 再部署；切到 `image` 时才走本机构建镜像 → 传输 `.tar.zst + deploy*.sh`。`.env.production` 不参与传输，需预先常驻目标机（见「生产部署 → 1. 准备环境文件」）。

---

> 多语言同构后端：本仓库另有 Go（`server_go/`）、Rust（`server_rust/`）实现，与本 NestJS 服务共库部署；前端为 `server_admin_ui/`（Vue3 + Element Plus）。各自部署见对应目录 README。

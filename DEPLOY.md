# qadmin 部署文档

三套主力后端（NestJS / Go / Rust）统一用 **Docker** 部署，共享同一 MySQL + Redis，可同时运行；前端通过 Nginx 把 `/api`、`/api-go`、`/api-rust` 反代到各后端。Go/Rust 也可直接交付原生二进制（见根 CLAUDE.md 发布决策）。参考实现后端（py/php/java/kotlin/csharp/ruby/swift/cpp/c）**统一用 Docker 发布**（c/cpp/swift 亦可产原生二进制作为补充交付），各带生产 `Dockerfile`，构建/运行同理（见 §三『参考实现后端镜像』）。

本文档面向生产服务器的手工运维。Jenkins 自动部署见各后端的 `Jenkinsfile`，与本文手工流程一致。本地开发可把所有 Docker 后端容器化（本机零工具链），见下节。

---

## 本地开发（Docker，容器内跑后端，本机零工具链）

不想在本机装 Node/bun、Python、PHP、JDK/Maven/Gradle、.NET、Ruby、Swift、C/C++ 工具链？10 个走 Docker 的后端（NestJS + py/php/java/kotlin/csharp/ruby/swift/cpp/c）都能在容器内跑：源码 bind-mount 进容器、改代码即时生效（能热重载的热重载，JVM 系与编译型手动重启重编）。Go/Rust 仍在本机跑（产原生二进制，dev 不容器化）。

每个后端一份 `Dockerfile.dev`（工具链 + 热重载）+ `docker-compose.dev.yml` + `Makefile`，各自管各自。

**前置**：先起 dev 栈（MySQL+Redis+ClickHouse）——仓库根 `npm run setup`（首次，含灌种子/建 CH 表）或 `npm run up`。

```bash
# 进入对应后端目录后执行
cd server                   # 或 servers_ref/{server_py,server_php,server_java,server_kotlin,server_csharp,server_ruby,server_swift,server_cpp,server_c}
make dev-build              # 构建 dev 镜像（首次较慢：装工具链/依赖）
make dev-up                 # 起容器
make dev-logs               # 跟随日志
make dev-rebuild            # 改了 Dockerfile.dev 或依赖后：no-cache 重打镜像 + 刷新匿名卷 + 重起
make dev-restart            # java/kotlin 无热重载，改代码后重启生效
make dev-reload             # PHP 专用：Workerman 优雅 reload（不重启容器）
make dev-sh                 # 进容器排查
make dev-down               # 停容器
```

dev 端口（宿主机 `127.0.0.1`）：NestJS `3000` / kotlin `9311` / java `9411` / py `9511` / csharp `9611` / php `9911` / ruby `10011` / swift `10111` / cpp `10211` / c `10311`。容器内用服务名 `mysql:3306`、`redis:6379`、`clickhouse:8123` 直连 dev 栈，连接串由 compose 覆盖各后端 `.env.development`（无需改它们的配置文件）。NestJS 也可不走容器，直接本机 `npm run dev`。

热重载能力：NestJS（swc watch）、py（uvicorn --reload）、csharp（dotnet watch）即时生效；php 用 `make dev-reload`；java/kotlin 无 devtools、ruby/swift/cpp/c 改代码后重编/重载，均用 `make dev-restart`。首次 `make dev-build` 后 java/kotlin/csharp 首启会下载依赖（m2/gradle/nuget 已用具名卷缓存，后续快），swift 首启全量编译较慢（SPM 缓存具名卷加速增量）。

### 跨后端登录态边界

dev 栈共享 MySQL+Redis + 统一 JWT 密钥 + 多租户 ON（NestJS/py/php/java `TENANT_ENABLE=true`、C# `App__TenantEnable=true`）。参考后端里，NestJS/py/php/java/csharp 这 5 端的多租户登录**全链路**已补齐：跨后端 token 互认对这 5 端的**所有用户**（含非系统租户）成立。

- **账号密码登录**（对齐 NestJS LocalStrategy）：从 `tenant-id` 头取客户端租户；body `tenantId` 仅作前端附带值/一致性兜底，不参与后端租户来源判定。随后 `validTenant` 校存在/启用/未过期 → 落租户上下文 → 在该租户内查 user → 按用户真实 `tenant_id` 签发。PHP: LoginController/LoginService；C#: auth_service（其中间件先按 `tenant-id` 头建上下文，缺失时抛 `TENANT_MISSING`）。
- **社交登录**（对齐 NestJS issueTokenForSocial）：忽略租户过滤全局查 user → 复核 del/status → `validTenant(user.tenant)` → 在用户真实租户上下文按真实 `tenant_id` 签发。PHP: SocialService；C#: social_controller。
- **每请求回源复核**：PHP `AuthService::validateToken` 原本已有；C# `jwt_auth_middleware` 本次补齐（`del_flag`/`status`/`tenant_id`，错误码 `USER_NOT_EXIST`/`USER_DISABLED`/`TENANT_CHANGED`），禁用/删除/迁移租户后旧 token 立即失效。
- 以上改动均带 `[人工决策-2026-06-29 14:45:33]` 标记。**前端契约**：登录请求必须带 `tenant-id` 头；缺失时按 NestJS 语义返回 `TENANT_MISSING`。
- **例外 kotlin**：基座、无租户概念（AppProps 无 tenant 字段），不签 tenantId、不隔离；其 token 仅系统租户(0)场景与其余 5 端一致。要全量多租户须单独移植其租户模块。
- **未核对 Go/Rust**：全量对齐后端但不在本 dev compose 内，本次未核对其登录 tenant 链路；若要并入需另行核对。

注：dev 种子的演示租户(1/2/3)基本无用户，测非系统租户登录需先在「租户管理」建租户 + 用户。若改用单租户 dev：把全端 `TENANT_ENABLE`（C# `App__TenantEnable`）统一为 `false`。

---

## 总览

### 目录结构（宿主机）

每个后端独占一个子目录（配置 + 日志），上传文件三端共享，整体在 `/data/docker/qadmin/` 下：

```
/data/docker/qadmin/
├── nest/                       # NestJS（容器 qadmin_nest）
│   ├── .env.production         #   环境变量（首次手动放，git 忽略）
│   └── logs/
├── go/                         # Go（容器 qadmin_go）
│   ├── config/
│   │   └── config.production.yaml   # YAML 配置（首次手动放，git 忽略）
│   └── logs/
├── rust/                       # Rust（容器 qadmin_rust）
│   ├── .env.production         #   环境变量（首次手动放，git 忽略）
│   └── logs/
└── shared/
    └── uploads/                # 三端共享上传，nginx 直接 serve
```

容器内统一约定：日志 `/app/data/logs`、上传 `/app/data/uploads`。

### 三端对照

| 后端 | 容器名 | 镜像名 | 端口 | API 前缀 | 配置文件 | 配置注入方式 |
|------|--------|--------|------|----------|----------|--------------|
| NestJS | `qadmin_nest` | `qadmin_nest`(node) / `qadmin_nest_bun`(bun) | 3100 | `/api` | `nest/.env.production` | `--env-file` |
| Go | `qadmin_go` | `qadmin_go` | 9722 | `/api-go` | `go/config/config.production.yaml` | `--env APP_ENV` + 挂载 config 目录 |
| Rust | `qadmin_rust` | `qadmin_rust` | 9812 | `/api-rust` | `rust/.env.production` | `--env APP_ENV` + 挂载 .env 文件 |

> 三端配置注入方式不同：NestJS 用 `--env-file` 直接注入；Go 读 YAML（靠 `APP_ENV` 选 `config.${APP_ENV}.yaml`），配置目录挂进容器；Rust 用 dotenvy 自读 `.env.${APP_ENV}`，必须把该文件挂进容器工作目录并设 `APP_ENV`。

### 基础设施

| 组件 | 版本 | 说明 |
|------|------|------|
| Docker | 20+ | 宿主机只需 Docker，构建在镜像内完成 |
| MySQL | 8.0 | 生产库 `qadmin`，三端共用 |
| Redis | 6+ | 三端共用，按 `REDIS_DB` 分库 |

时区：容器内统一 `TZ=UTC`，DB 存 UTC，前端按北京时间展示。

---

## 一、首次部署准备（每个后端一次）

### 1. 建目录

```bash
mkdir -p /data/docker/qadmin/nest/logs
mkdir -p /data/docker/qadmin/go/config
mkdir -p /data/docker/qadmin/go/logs
mkdir -p /data/docker/qadmin/rust/logs
mkdir -p /data/docker/qadmin/shared/uploads
```

### 2. 准备数据库（生产库不存在时）

```bash
mysql -uroot -p -e "CREATE DATABASE qadmin DEFAULT CHARSET utf8mb4;"
mysql -uroot -p -e "CREATE USER 'qadmin'@'%' IDENTIFIED BY '你的密码'; GRANT ALL ON qadmin.* TO 'qadmin'@'%';"
# 导入种子（在仓库根执行，或 scp 到服务器）
mysql -uqadmin -p qadmin < server_data/shared/mysql/init.sql
```

默认管理员：`admin` / `admin123`。

### 3. 写配置文件（含密钥，git 忽略，首次手动放、之后常驻）

#### NestJS — `/data/docker/qadmin/nest/.env.production`

```dotenv
SERVER_PORT=3100
APP_ENV=production
IS_OPEN_DOC=false
API_GLOBAL_PREFIX=/api
UPLOAD_PATH=/app/data/uploads

DB_TYPE=mysql
DB_HOST=127.0.0.1
DB_PORT=3306
DB_DATABASE=qadmin
DB_USER=qadmin
DB_PASSWORD=你的密码
DB_SYNCHRONIZE=false
DB_LOGGING=false

IS_USING_REDIS=true
REDIS_HOST=127.0.0.1
REDIS_PORT=6379
REDIS_DB=0
REDIS_PASSWORD=你的密码

JWT_SECRET=换成随机长字符串   # openssl rand -hex 32
```

#### Go — `/data/docker/qadmin/go/config/config.production.yaml`

```yaml
app:
  env: production
  port: 9722
  api_prefix: /api-go
  is_open_doc: false
  jwt_secret: "换成随机密钥"        # openssl rand -base64 32，留空或占位会拒绝启动
  token_period: 2592000
  disable_cron: false
  upload_path: "/app/data/uploads"  # 容器内路径，挂载到 shared/uploads

db:
  host: 127.0.0.1
  port: 3306
  database: qadmin
  user: qadmin
  password: 你的密码
  max_idle_conns: 10
  max_open_conns: 50
  peer_reserved_conns: 200
  log_mode: false

redis:
  host: 127.0.0.1
  port: 6379
  db: 9
  password: 你的密码

log:
  level: info
  http_log_style: "off"

public:
  domain: "https://你的域名"
  public_api_prefix: /api-go

monitor:
  cron: "0 */5 * * * *"
```

#### Rust — `/data/docker/qadmin/rust/.env.production`

```dotenv
APP_ENV=production
SERVER_PORT=9812
API_GLOBAL_PREFIX=/api-rust
IS_OPEN_DOC=false
LOG_LEVEL=info
DISABLE_CRON=false
UPLOAD_PATH=/app/data/uploads     # 容器内路径，挂载到 shared/uploads

JWT_SECRET=换成随机密钥           # 占位值会 panic 拒绝启动
TOKEN_PERIOD=2592000

DB_HOST=127.0.0.1
DB_PORT=3306
DB_USER=qadmin
DB_PASSWORD=你的密码
DB_DATABASE=qadmin
DB_POOL_PEER_RESERVED=300

REDIS_HOST=127.0.0.1
REDIS_PORT=6379
REDIS_PASSWORD=你的密码
REDIS_DB=9

PUBLIC_DOMAIN=https://你的域名
```

> 三端 Redis 共用一个实例，靠 `REDIS_DB` 分库（nest=0、go/rust=9 等），按实际规划填，勿冲突。

---

## 二、Jenkins 自动部署

各后端 `Jenkinsfile` 触发参数：

- **NestJS**（`server/Jenkinsfile`）：`ENV`=production、`MODE`=source/image（默认 source）、`RUNTIME`=bun/node（默认 bun）、`BUNDLE_UI`=是否合并前端。
- **Go**（`server_go/Jenkinsfile`）：`ENV`=production、`MODE`=source/image（默认 source）。
- **Rust**（`server_rust/Jenkinsfile`）：`ENV`=production、`MODE`=source/image（默认 source）。
- **参考实现**（`servers_ref/{server_py,server_php,server_java,server_kotlin,server_csharp,server_ruby,server_swift,server_cpp,server_c}/Jenkinsfile`）：`ENV` + `MODE`，流程与三主力一致。

流程统一：默认走 source 模式（Jenkins 打源码包 → SSH 传 `src_bundle.tar.gz + deploy.sh` → 目标机 `docker build` + 部署）；切到 image 模式时改为 Jenkins 构建镜像 → `docker save | zstd` 压缩 → SSH 传 `.tar.zst + deploy.sh` → 远程 `deploy.sh` 部署。两种模式都复用同一套蓝绿切换 + 健康检查 + 失败自动回滚逻辑。配置文件不参与传输，需预先常驻目标机（见上）。

> Jenkins 预置：NodeJS 工具名 `v24`、SSH Server 名 `us_1`，名字须与 Jenkinsfile 逐字一致。

### 开源演示发布（每次清空数据重建，统一接管多后端）

`server_data/demo_deploy/Jenkinsfile.demo` 是开源演示服务器专用流水线，一个 job 接管全部 8 个后端的发布（与前端切换器的 8 后端一一对齐）。参数：

- `BACKEND`=nestjs/go/rust/py/php/java/kotlin/csharp（发哪个后端，一次发一个）
- `MODE`=source/image（默认 source，目标机构建优先；Go 的 source 是特例，见下）
- `RESET_DATA`=是否清空 MySQL+Redis+ClickHouse 从种子重建（默认 true，部署即全新）
- `RUNTIME`=bun/node（默认 bun）、`BUNDLE_UI`=是否合并前端（仅 nestjs 用）

**架构（跨域行为归上层 + 下层领域闭环）**：数据重建是跨后端的全局一次性动作（8 端共享同一 MySQL/Redis/CH），由流水线独立前置 stage 跑一次，与具体后端解耦；各后端构建/部署是各自闭环，复用其原版 `deploy.sh`（已统一契约 `bash deploy.sh <IMAGE> <TAG> <ENV> <MODE>`：`source`=目标机解压源码后 `docker build`、`image`=Jenkins 构建镜像后传 `.tar.zst`，蓝绿切换 + 回滚 + 健康检查、**不碰数据**）。NestJS 因前端合并 + node/bun 双运行时单列分支，其余 7 端由数据驱动的 `backendConf` 表收敛为统一构建/部署逻辑。

**Go 的 `source` 是特例**（`[人工决策-2026-08-07 11:34:12]`，标记在 `server_go/deploy.sh`）：语义是「Jenkins 编译二进制 → 传二进制 → 目标机装配瘦镜像（`Dockerfile.bin`，只有一层 `COPY`）」，不是其余后端的「传源码 → 目标机全量 `docker build`」。原因是目标机上从零编译整个 Go 依赖树（gin/gorm/go-redis…）要好几分钟，而 Go 交叉编译零负担（`CGO_ENABLED=0` 纯静态，产物可直接跑 alpine），编译放 Jenkins 则 workspace 的 `GOCACHE` 跨构建持久、增量只几十秒。Go 工具链装在 `${WORKSPACE}/.go/`（Jenkins 跑在容器里，全局装的容器重建即丢）。**Jenkins 侧前提**：需 `curl` 或 `wget`（下工具链）+ `sha256sum` 或 `shasum`（校验），缺失即 fail-fast 并提示改用 `MODE=image`。

**工具链信任模型**：编译器是发布产物的信任根，故缓存的是「已校验的 tarball」而不是「已安装」这个结论——每次构建都按仓库里的 `GO_SHA256` 复验 `.go/go<ver>.linux-amd64.tar.gz`，再由验证过的字节重新解压覆盖 `.go/go<ver>/`。这样篡改解压树会被覆盖、篡改 tarball 会被校验拦下；若只在首次下载时校验、之后凭 `go version` 匹配就跳过，一份同版本号的恶意 `go` 二进制被放进 workspace 后会长期生效。代价是每次多一次 sha256（66MB，约 0.3s）+ 一次解压（几秒），真正省时间的 `GOCACHE`/`GOMODCACHE` 不受影响。升 `GO_VERSION` 必须同步更新两处 Jenkinsfile 的 `GO_SHA256`（取自 `https://go.dev/dl/?mode=json` 对应版本的 `files[].sha256`），旧版本的 tarball 与解压树会在下次构建自动清掉。Rust **不**这么做：它动态链接（要静态得改造 musl target）、`target/` 增量缓存动辄数 GB，且 `server_rust/Dockerfile` 的 BuildKit `--mount=type=cache` 已让它增量命中；`server_go/Dockerfile`（含 builder stage，供 `image` 模式与本机自足验证用）也已补上同款 cache mount。

**跨机步骤的超时与重试契约**（`[人工决策-2026-08-07 12:08:45]`）：`sshPublisher` 的 `execTimeout` **只管远端命令执行，不覆盖 SFTP 建连**——会话僵死时 stage 会永久挂起而非失败（llysc 2026-07-14 两次：僵尸会话挂 12 小时 + 卡在 `cd`）。故所有 `sshPublisher` 外层包 `timeout`。但**能否 `retry` 取决于远端操作是否可重入**：Jenkins 侧 `timeout` 只中断本地等待，**不能证明远端命令已停止**，所以

- **部署可 retry**：`deploy.sh` 幂等、自带蓝绿切换与回滚，且已加 `flock` 互斥，排队执行结果收敛。
- **数据重建不 retry**：`reset_data.sh` 做 `DROP TABLE` / `FLUSHDB` / `DROP DATABASE`，不可回滚。超时应人工确认目标机状态，而非再打一遍。

**远端互斥（`flock`）**：所有 `deploy.sh` 与 `reset_data.sh` 开头自举 `flock` 重入自身，防并发——并发来源不止 Jenkins 重试，手动重跑、多 job 并发同样会。锁文件在 `/var/lock/qadmin_deploy_<后端>.lock`；**`server/deploy.sh` 与 `server/deploy_bun.sh` 共用 `qadmin_deploy_nest.lock`**（两者操作同一个容器 `qadmin_nest`，各持一把等于没锁）。部署用**阻塞等待**（`flock -w`，排队后收敛）；`reset_data.sh` 用**非阻塞拒绝**（`flock -n`，抢不到即失败——排队只会让两次破坏性重置依次执行，达不到防护目的）。`flock` 缺失时告警继续，不因缺工具阻断发布。

**数据重建** `server_data/demo_deploy/reset_data.sh`：连接信息从 `.env.reset` 读（含密钥，常驻目标机 `/data/docker/qadmin/_reset/`、git 忽略、不经 Jenkins 传输；`init.sql`/`clickhouse_ddl.sql` 不含密钥，随脚本一起传）。

- **MySQL**：DROP 库内所有表 + 灌 `init.sql`（部署账号通常只有库内权限、无 `DROP DATABASE`，故不整库删；DROP 全部表已覆盖 init.sql 不含的历史孤儿表）。
- **Redis**：`FLUSHDB` 当前 `REDIS_DB`（运行态从 MySQL 自愈重建）。
- **ClickHouse**：`DROP DATABASE` + 重灌 DDL（`__DB__` 替换为 `CLICKHOUSE_DATABASE`）。与其他项目共用实例时只动自己那个库；`.env.reset` 无 CH 配置或容器不存在则跳过（CH 弱依赖）。

数据清空不可回滚（演示数据一次性）：reset 任一步失败即非零退出、流水线中止，不再部署后端。后端部署阶段失败则由各后端 `deploy.sh` 自身的健康检查 + 回滚兜底。

「中止」靠 reset stage 末尾显式检查 `currentBuild.result` 并 `error()` 实现（`[人工决策-2026-08-07 17:53:41]`）——**不能只依赖 `sshPublisher` 的 `failOnError: true`**：它只把 build result 置为 FAILURE、不抛异常，declarative pipeline 会继续进入后续 stage，把前端构建等本地步骤白跑一遍，最后才在部署 stage 打印 `Current build result is [FAILURE], not going to run.`。

该检查成立的前提是 **reset 必须是全流水线第一个接触目标机的 stage**——`currentBuild.result` 是全局的，若前面有别的 stage 把它标脏，这里就会误判中止。曾短暂加过一个 `[probe]` 连通性诊断 stage 放在 reset 之前，后被移除：它无法同时满足「可靠判定探测成败」与「不污染 result」——`failOnError: true` 会标脏 result 连累 reset 的检查，`failOnError: false` 则语义上失败不抛异常、`try/catch` 永远走成功分支从而输出错误结论；而绕开插件去读构建日志需要 `currentBuild.rawBuild`，其 javadoc 明确标注 *"Intentionally not Whitelisted"*，沙箱下会被拒绝。目标机负载等诊断信息改为并入 reset 远端命令的第一行输出（`[remote] <时间> load ...`），卡住时同样可见，且零额外风险。**在 reset 之前新增任何接触目标机的 stage 时，需重新评估这个前提。**

> 首次使用前在目标机准备 `.env.reset`：
> ```bash
> mkdir -p /data/docker/qadmin/_reset
> cat > /data/docker/qadmin/_reset/.env.reset <<'EOF'
> DB_HOST=127.0.0.1
> DB_PORT=3306
> DB_USER=qadmin
> DB_PASSWORD=你的密码
> DB_DATABASE=qadmin
> REDIS_HOST=127.0.0.1
> REDIS_PORT=6379
> REDIS_PASSWORD=你的密码
> REDIS_DB=0
> CLICKHOUSE_USER=default
> CLICKHOUSE_PASSWORD=你的密码
> CLICKHOUSE_DATABASE=qadmin
> EOF
> ```
> CH 库首次需手动建表：`sed 's/__DB__/qadmin/g' clickhouse_ddl.sql | docker exec -i clickhouse clickhouse-client --user default --password 你的密码 --multiquery`（reset 流程也会自动重建，此步仅为首次校验连通）。NestJS `.env.production` 另需补 `CLICKHOUSE_URL/USER/PASSWORD/DATABASE` 供应用连接。

---

## 三、手工部署 / 运维命令

下面以 Go 为例给全套命令；NestJS、Rust 把容器名/目录/镜像名替换即可（见对照表）。镜像 tar 由 Jenkins 产出或本地 `docker save` 得到。

### 导入镜像

```bash
cd /data/docker/qadmin/go
zstd -d qadmin_go.tar.zst --stdout | docker load
```

### 一键部署（推荐，含健康检查 + 自动回滚）

```bash
cd /data/docker/qadmin/go
# 用法: bash deploy.sh <镜像名> <标签> <环境> <模式: image|source>
bash deploy.sh qadmin_go 1 production image
```

### 手动启动（不走 deploy.sh 时）

各后端 `docker run` 参数不同，注意配置注入方式：

**NestJS**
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

**Go**（挂载 config 目录，靠 APP_ENV 选 YAML）
```bash
docker run -d --name qadmin_go \
  --network=host --restart=unless-stopped \
  --memory=2g --stop-signal SIGTERM \
  --env APP_ENV=production --env TZ=UTC \
  -v /data/docker/qadmin/go/config:/app/config:ro \
  -v /data/docker/qadmin/go/logs:/app/data/logs \
  -v /data/docker/qadmin/shared/uploads:/app/data/uploads \
  qadmin_go:1
```

**Rust**（挂载 .env 文件，靠 APP_ENV 选 .env）
```bash
docker run -d --name qadmin_rust \
  --network=host --restart=unless-stopped \
  --memory=2g --stop-signal SIGTERM \
  --env APP_ENV=production --env TZ=UTC \
  -v /data/docker/qadmin/rust/.env.production:/app/.env.production:ro \
  -v /data/docker/qadmin/rust/logs:/app/data/logs \
  -v /data/docker/qadmin/shared/uploads:/app/data/uploads \
  qadmin_rust:1
```

### 重启 / 停止 / 删除

```bash
docker restart qadmin_go              # 重启
docker stop --time=35 qadmin_go       # 优雅停止（留 35s 退出）
docker rm -f qadmin_go                # 删除容器（数据在挂载目录，不丢）
```

### 查看状态 / 日志 / 进容器

```bash
docker ps --filter name=qadmin                  # 所有 qadmin 容器状态
docker images qadmin_go                          # 镜像版本
docker logs -f qadmin_go                         # 实时日志（生产日志走容器 stdout/stderr）
docker logs --tail 200 qadmin_go                 # 看最近 200 行，排查启动失败最常用
docker exec -it qadmin_go sh                     # 进容器排查
```

### 本地构建镜像（不用 Jenkins 时）

```bash
# Go：零依赖，秒级
cd server_go && docker build -t qadmin_go:1 .

# Rust：首次全量编译慢，BuildKit cache mount 缓解
cd server_rust && DOCKER_BUILDKIT=1 docker build -t qadmin_rust:1 .

# NestJS：node 运行时
cd server && docker build -t qadmin_nest:1 .
# NestJS bun 运行时
cd server && docker build -f Dockerfile.bun -t qadmin_nest_bun:1 .

# 导出成 tar 传到服务器
docker save qadmin_go:1 | zstd -3 -T0 > qadmin_go.tar.zst
```

### 参考实现后端镜像（py / php / java / kotlin / csharp / ruby / swift / cpp / c）

这 9 个参考后端各带生产 `Dockerfile`（多阶段 + 非 root + HEALTHCHECK），构建同理：

```bash
cd servers_ref/server_py     && docker build -t qadmin_py:1 .       # python:3.11-slim，uvicorn
cd servers_ref/server_php    && docker build -t qadmin_php:1 .      # php:8.3-cli + Workerman 扩展
cd servers_ref/server_java   && docker build -t qadmin_java:1 .     # maven 构建 → temurin JRE
cd servers_ref/server_kotlin && docker build -t qadmin_kotlin:1 .   # gradlew bootJar → temurin JRE
cd servers_ref/server_csharp && docker build -t qadmin_csharp:1 .   # dotnet publish → aspnet（framework-dependent）
cd servers_ref/server_ruby   && docker build -t qadmin_ruby:1 .     # ruby:3.3-slim，puma
cd servers_ref/server_swift  && docker build -t qadmin_swift:1 .    # swift:5.10-jammy 静态 stdlib 构建 → ubuntu:22.04
cd servers_ref/server_cpp    && docker build -t qadmin_cpp:1 .      # drogon 镜像构建 → ubuntu:24.04 + ldd 依赖拷贝
cd servers_ref/server_c      && docker build -t qadmin_c:1 .        # debian:bookworm 编译原生二进制 → bookworm-slim
```

配置注入与三主力一致：密钥/连接串不进镜像，运行时注入或挂载。

- **py / php**：用 `--env-file <prod .env>`（同 NestJS），或 `--env` 逐个传；端口 py 默认 9512、php 默认 9912，前缀 `/api-py`、`/api-php`。
- **java / kotlin**：`--env-file` 传环境变量（`SERVER_PORT`/`DB_*`/`REDIS_*`/`JWT_SECRET` 等），或用 Spring 标准 `SPRING_DATASOURCE_URL`/`SPRING_DATA_REDIS_*` 覆盖；端口由 `SERVER_PORT` 决定（java 默认 9412、kotlin 默认 9312），前缀 `/api-java`、`/api-kotlin`。
- **csharp**：挂载 `appsettings.Production.json` 到 `/app/`，或用层级环境变量 `Db__Host`/`Redis__Host`/`App__JwtSecret` 等覆盖；端口默认 9612，`/api-cs`。
- **ruby / swift / cpp / c**：全走 `--env-file`（`SERVER_PORT`/`API_GLOBAL_PREFIX`/`JWT_SECRET`/`DB_*`/`REDIS_*`/`UPLOAD_PATH=/app/data/uploads`，键名同各自 `.env.development`）；端口 ruby 默认 10012、swift 10112、cpp 10212、c 10312，前缀 `/api-ruby`、`/api-swift`、`/api-cpp`、`/api-c`。**ruby 生产另需 `SECRET_KEY_BASE`**（Rails 要求，`openssl rand -hex 64`）。

> **端口合同**：镜像内的监听端口、`EXPOSE`、`HEALTHCHECK` 全部由 `SERVER_PORT`（csharp 为 `App__Port`）驱动；各后端生产默认端口互不冲突，可同机同时运行——NestJS 3100 / Kotlin 9312 / Java 9412 / Python 9512 / C# 9612 / Go 9722 / Rust 9812 / PHP 9912 / Ruby 10012 / Swift 10112 / C++ 10212 / C 10312。改端口请用该环境变量，三者一起变，不会出现"按文档改了端口、健康检查仍打旧端口被误判 unhealthy"。
> **JWT 一致**：`JWT_SECRET`（csharp `App__JwtSecret`）各后端生产环境必须填同一值，否则跨后端 token 互验失败。

run 模式参考上面三主力的 `docker run`（`--network=host` + 挂载 `shared/uploads` 到 `/app/data/uploads`）。

---

## 四、停机发布顺序（有数据库 schema 变更时）

本项目每次发布清空 MySQL + Redis 从 `init.sql` 重建，不存在增量迁移。

```
开维护模式 → 等请求结束 → 停容器
  → mysql -uqadmin -p -e "DROP DATABASE qadmin; CREATE DATABASE qadmin DEFAULT CHARSET utf8mb4;"
  → mysql -uqadmin -p qadmin < server_data/shared/mysql/init.sql
  → redis-cli -a 密码 -n <db> FLUSHDB（清运行态，启动后从 MySQL 重建）
  → 启动新版本容器 → 关维护模式
```

无 schema 变更的普通发布：直接 `deploy.sh`，蓝绿切换不停机。

---

## 五、故障与回滚

- `deploy.sh` 自带健康检查（60s 内轮询服务端口）：失败自动回滚到旧容器（旧容器部署时被 rename 为 `*_old` 保留）。正常发布无需人工干预。
- **手动回滚**：用上一个镜像 tag 重跑 `deploy.sh`，或直接 `docker run` 旧 tag（参数同上）。
- 查看部署失败原因：`docker logs --tail 100 qadmin_go`。

---

## 六、Nginx 反代（参考）

前端静态走 history 模式，各后端按前缀反代，上传目录由 nginx 直接 serve（切换后端不影响文件访问）。前端切换器(8 后端)用前缀路由，nginx 须与之逐一对应——各后端内部前缀即带语言后缀（Rust 已统一为 `/api-rust`），直接透传不去前缀：

```nginx
location /api/       { proxy_pass http://127.0.0.1:3100/api/; }      # NestJS
location /api-go/    { proxy_pass http://127.0.0.1:9722/api-go/; }   # Go
location /api-rust/  { proxy_pass http://127.0.0.1:9812/api-rust/; }   # Rust
location /api-py/    { proxy_pass http://127.0.0.1:9512/api-py/; }   # Python
location /api-php/   { proxy_pass http://127.0.0.1:9912/api-php/; }  # PHP
location /api-java/  { proxy_pass http://127.0.0.1:9412/api-java/; } # Java
location /api-kotlin/ { proxy_pass http://127.0.0.1:9312/api-kotlin/; } # Kotlin
location /api-cs/    { proxy_pass http://127.0.0.1:9612/api-cs/; }   # C#
location /api-ruby/  { proxy_pass http://127.0.0.1:10012/api-ruby/; }  # Ruby
location /api-swift/ { proxy_pass http://127.0.0.1:10112/api-swift/; } # Swift
location /api-cpp/   { proxy_pass http://127.0.0.1:10212/api-cpp/; }   # C++
location /api-c/     { proxy_pass http://127.0.0.1:10312/api-c/; }     # C
location /upload/    { alias /data/docker/qadmin/shared/uploads/; }  # 上传直接 serve
location /           { try_files $uri $uri/ /index.html; }           # 前端 SPA
```

> 生产端口对照：nest 3100 / kotlin 9312 / java 9412 / py 9512 / cs 9612 / go 9722 / rust 9812 / php 9912 / ruby 10012 / swift 10112 / cpp 10212 / c 10312。各后端 `.env.production`(csharp 为 `appsettings.Production.json`)的 `API_GLOBAL_PREFIX` 须与前端切换器前缀一致(py 设 `/api-py`、java `/api-java` 等)。前端切换器当前只含 8 后端，ruby/swift/cpp/c 未纳入切换器与演示流水线，反代条目按需启用。

> 后端会主动返回 502/503 作为业务降级（如 ClickHouse 缺失自愈降级），前端要读响应体里的 `{ code, msg, errCode }`。server 级须加 `proxy_intercept_errors off;`（不让 nginx 用错误页替换后端 JSON；面板全局若开了拦截，站点内显式关掉覆盖它），且本 server 内不要为 502/503 配 `error_page`。完整可直接用的 server 配置见仓库根 `nginx.conf.example`。

---

> 说明：Go/Rust 镜像首次构建需在有 Docker 的机器上执行并验证能否正常起容器（本仓库新增了 `server_go/Dockerfile`、`server_rust/Dockerfile`）。验证命令见各后端 README 或用上面「本地构建镜像」+「手动启动」走一遍，确认健康检查通过（Go `curl localhost:9722/api-go/`、Rust `curl localhost:9812/api-rust/`、NestJS `curl localhost:3100/api/`）。

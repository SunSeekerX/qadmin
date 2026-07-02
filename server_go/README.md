# server_go

## 环境安装

Windows：下载 https://go.dev/dl/ 选择 `go1.26.2.windows-amd64.msi`

WSL：
```bash
curl -sLO 'https://go.dev/dl/go1.26.2.linux-amd64.tar.gz'
sudo rm -rf /usr/local/go
sudo tar -C /usr/local -xzf go1.26.2.linux-amd64.tar.gz
rm go1.26.2.linux-amd64.tar.gz

# ~/.zshrc 添加
export PATH=$PATH:/usr/local/go/bin
export GOPATH=$HOME/go
export PATH=$PATH:$GOPATH/bin
```

## 常用命令

```bash
go run ./cmd/server           # 开发运行
air                           # 热重载开发 (需安装 air)
air -- --dev-log              # 热重载 + 分级落盘 server_data/shared/logs/go/ (排查用)
go build -o server ./cmd/server  # 本机构建
go mod tidy                   # 整理依赖
go vet ./...                  # 静态检查
go test ./...                 # 运行测试
make                          # 查看所有 make 命令
```

## 开发日志（分级落盘到 server_data/shared/logs/go/）

按需落盘的运行日志，对标 NestJS 的 `pnpm dev:log`，默认不写、要排查时才开。

- 开启方式（三个 shell 写法一致）：`air -- --dev-log`
  - 等价：`DEV_LOG=1` 环境变量（PowerShell `$env:DEV_LOG=1; air` / cmd `set DEV_LOG=1 && air` / WSL `DEV_LOG=1 air`）
  - `--dev-log` flag 只是帮你把 `DEV_LOG=1` 设上，跨平台统一记 `air -- --dev-log` 即可
- 路径：`server_data/shared/logs/go/{debug,info,warn,error}.log`（三套后端共用 `server_data/shared/logs/<backend>/`），每级别独占一个文件（error.log 含 error 及以上）
  - 看错误直接 `cat ../server_data/shared/logs/go/error.log`（cwd 在 server_go）；air 每次重启截断，仅保留本次会话
- 内容：结构化日志，ANSI 颜色码已剥离，方便 grep
- 仅 dev 环境生效（`APP_ENV != production`），生产不写
- 实现：zap 按级别建 4 个 core（每 core 一个 LevelEnablerFunc → 一个文件），原生精确分级

> air 已开 `send_interrupt = true`：Ctrl+C 先发中断信号、等 `kill_delay`(2s) 再强杀，让 Go 走完优雅关闭（flush 计费统计/配额、关 DB/Redis），对齐 NestJS 的关停日志。Windows 原生若仍被 air 强杀，用 `docker stop`/SIGTERM 路径验证优雅关闭。

## 配置管理

配置文件分两类：

- **已提交进仓库**：`config.example.yaml`（模板）、`config.development.yaml`（本地开发默认，连本机 dev docker 栈，无生产凭证）
- **被 `.gitignore` 忽略、不进仓库**：`config.production.yaml` / `config.production_hk.yaml` / `config.production_ai01.yaml`（含真实凭证，需手工从模板复制并填写后放置）

```bash
# 开发环境：config.development.yaml 已随仓库提供（连本机 dev docker 栈），可直接用、按需改
# 生产环境：从模板复制后填写真实凭证（生成的 config.production*.yaml 已被 .gitignore 忽略，不进仓库）
cp config/config.example.yaml config/config.production.yaml
# 然后编辑文件，填写 jwt_secret（必填，留空启动会 panic）、db/redis 凭证等
```

配置文件布局，通过 `APP_ENV` 或 `-env` 参数切换：

```
config/
├── config.go                    # 配置结构体 + 加载逻辑
├── config.example.yaml          # 配置模板，已提交（复制后填写）
├── config.development.yaml      # 开发环境 (默认)        ← 已提交（连本机 dev docker 栈）
├── config.production.yaml       # 生产环境               ← 含真实凭证，.gitignore 忽略不进仓库，手工放置
├── config.production_hk.yaml    # HK 生产环境            ← 含真实凭证，.gitignore 忽略不进仓库，手工放置
└── config.production_ai01.yaml  # AI01 生产环境          ← 含真实凭证，.gitignore 忽略不进仓库，手工放置
```

```bash
go run ./cmd/server                     # 默认读 config.development.yaml
APP_ENV=production ./server             # 读 config.production.yaml
./server -env production_hk             # 读 config.production_hk.yaml
./server -env production_ai01           # 读 config.production_ai01.yaml
```

代码中通过 `config.C.App.Port` 访问。

## 构建

```bash
# 生产构建 (Linux amd64)
CGO_ENABLED=0 GOOS=linux GOARCH=amd64 go build -ldflags="-s -w" -trimpath -o server ./cmd/server

# Windows PowerShell 交叉编译
$env:GOOS="linux"; $env:GOARCH="amd64"; $env:CGO_ENABLED="0"
go build -ldflags="-s -w" -trimpath -o server ./cmd/server
```

| 参数 | 作用 |
|---|---|
| `CGO_ENABLED=0` | 纯静态编译，不依赖系统 C 库 |
| `GOOS=linux GOARCH=amd64` | 交叉编译目标 |
| `-ldflags="-s -w"` | 去掉调试符号，减小体积约 30% |
| `-trimpath` | 去掉编译路径信息 |

## 部署

### Jenkins 流水线

三阶段：构建镜像 / 打包源码 -> 传输 -> 目标机 Docker 部署

1. `image` 模式：Jenkins 上 `docker build` -> `docker save | zstd` 压缩镜像
2. `source` 模式：打源码包，传到目标机后由目标机 `docker build`
3. sshPublisher 只传镜像包/源码包 + `deploy.sh`，远程执行 Docker 部署（`config.<env>.yaml` 含凭证，不在仓库内，首次部署手动放到目标机 `/data/docker/qadmin/go/config/`，后续复用）

三个环境：

| 环境 | SSH 目标 | 容器名 |
|---|---|---|
| production | us_1 | qadmin_go |
| production_hk | us_1 | qadmin_go_hk |
| production_ai01 | us_1 | qadmin_go_ai01 |

> SSH 目标即 Jenkins SSH Server 的 configName，须为 `us_1`，与 `server_go/Jenkinsfile`、`DEPLOY.md` 逐字一致。

### 服务器目录结构

```text
/data/docker/qadmin/
├── go/                            # Go 后端
│   ├── config/
│   │   └── config.production.yaml
│   ├── logs/
│   └── deploy.sh
└── shared/
    └── uploads/                   # 各后端共享上传
```

### deploy.sh 四步流程

1. `image` 模式 `docker load` / `source` 模式远程 `docker build`
2. 旧容器 rename 为 `*_old` 并停止，保留回滚点
3. `docker run` 新容器（挂载 `config/`、`logs/`、`shared/uploads/`）
4. 60 秒健康检查，失败自动回滚到上一容器

保留最近 3 个镜像 tag，旧镜像自动清理。

### Docker 容器管理

```bash
docker restart qadmin_go              # 重启
docker stop --time=35 qadmin_go       # 停止
docker rm -f qadmin_go                # 删除容器
docker ps --filter name=qadmin_go     # 查看状态
```

### 日志查看

```bash
# 生产日志走容器 stdout/stderr
docker logs -f qadmin_go

# 最近 200 行
docker logs --tail 200 qadmin_go
```

Go 生产环境默认不额外写文件日志；`/data/docker/qadmin/go/logs/` 目录用于挂载约定保留，但常规排障请直接看 `docker logs`。

### 停止容器 + 清理部署目录

```bash
docker rm -f qadmin_go
```

如果需要彻底清除部署目录（包括配置、日志、deploy.sh），再单独执行：

```bash
rm -rf /data/docker/qadmin/go/
```

注意：清除后下次 Jenkins 部署会自动重建目录结构，但配置文件需要重新放置。

### 健康检查

deploy.sh 从对应环境的配置文件动态读取端口和 api_prefix：

| 环境 | 端口 |
|---|---|
| production | 9712 |
| production_hk | 9713 |
| production_ai01 | 9712 |

```bash
curl -sf http://localhost:<端口>/api-go/
```

## 数据库 Schema 管理 (Atlas)

用 Atlas 做开发环境的 schema 同步，以及开发库与生产库的 diff 对比。

```
server_go/
├── atlas.hcl                  # Atlas 配置
├── cmd/atlas_loader/main.go   # GORM 实体加载器
└── cmd/atlas_url/main.go      # 从 config.yaml 提取数据库 URL
```

### 同步 Go struct 到开发库

```bash
# Linux/Mac/WSL
ATLAS_URL=$(go run ./cmd/atlas_url development) atlas schema apply --env dev

# Windows PowerShell
$env:ATLAS_URL = $(go run ./cmd/atlas_url development); atlas schema apply --env dev
```

### 对比开发库和生产库

```bash
atlas schema diff \
  --from "$(go run ./cmd/atlas_url production)" \
  --to "$(go run ./cmd/atlas_url development)"
```

无输出 = 完全一致。有输出 = 生产还差这些 SQL。

### 新增实体

在 `cmd/atlas_loader/main.go` 的 `gormschema.New("mysql").Load(...)` 中加一行 `&yourmodel.YourNewEntity{}`，然后执行上面的同步命令。

### 安全配置

- `diff.skip.drop_table = true`，防止误删整张表
- `dev = "docker://mysql/8/dev"` 作为临时库（需要本机有 Docker）

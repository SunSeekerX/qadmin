# server_csharp（C# 管理后台基座）

第 N 套同构管理基座，用 **.NET 10 + ASP.NET Core + SqlSugar + StackExchange.Redis** 实现，范围 = system / login / monitor，与 `server`(NestJS) / `server_go` / `server_rust` 同构。

## 对齐口径（关键）

全部后端共享同一 MySQL + Redis，可共享登录态。本项目对齐 NestJS 真值源（表名以 `server_data/shared/mysql/init.sql` 为唯一准，Redis key 以 `src/infrastructure/redis/redis_keys.cs` 为准，二者均逐字对齐 NestJS）：

| 维度 | 取值 |
|------|------|
| 表名 | 系统表 `sys_` 前缀、监控表 `mon_` 前缀：`sys_user`/`sys_role`/`sys_menu`/`sys_dept`/`sys_post`/`sys_dict_type`/`sys_dict_data`/`sys_config`/`sys_notice`/`sys_job`/`mon_oper_log`/`mon_logininfor`/`mon_job_log`，连接表 `sys_user_role`/`sys_user_post`/`sys_role_menu`/`sys_role_dept`（列 snake_case：`user_id`/`role_id`/`menu_id`/`dept_id`/`post_id`），自引用/外键列 `dept_dept_id`/`parent_menu_id`/`parent_dept_id`/`dict_type_dict_id` |
| Redis key | 统一 `qadmin:` 全前缀：`qadmin:admin:token:{uid}`、`qadmin:captcha:{uuid}`、`qadmin:sys:config:{k}`、在线 `qadmin:admin:online:{uid}:{sid}`、cron 锁 `qadmin:lock:cron:{jobId}:{分钟桶}`（与 NestJS/Go/Rust **共享登录态/在线/验证码/cron 互斥**） |
| 响应壳 | 平铺 `{code,msg,...data}`（对齐 NestJS `AjaxResult.success` 的 `Object.assign`）；分页 `{code,msg,rows,total}`；getInfo `{code,msg,user,roles,permissions}`；成功 msg=`Ok`；业务错误 HTTP 200 + code 500，登录态 HTTP 401/code 401 |
| 密码 | 纯 bcrypt（salt 字段留空），种子 admin/admin123 |
| JWT | HS256，claims `{userId,pv,sid,tenantId}`，`JwtSecret` 必须与其它后端一致（dev 默认已对齐 `qadmin-dev-shared-jwt-secret`）；状态化（每请求查 Redis token + 版本号） |

> **数据库无需新建表**：发布即全新，只有 `server_data/shared/mysql/init.sql`（已含 `sys_ui_pref`、`sys_tenant` 等全部表与种子），无增量迁移。本项目**启动不做任何 DDL**。

## Worker（与其它后端共存）

NestJS 本身没有 worker 注册表；本项目复用 Go/Rust 的 `qadmin:workers`（Hash, field=workerId, value=`{lang,pid,hostname,startedAt}`）+ 心跳 `qadmin:worker:{id}:heartbeat`(TTL30s/续10s) + 快照 `qadmin:worker:{id}:snapshot:process`(TTL60s)，让 C# 作为 worker 出现在监控 worker 列表。

- workerId = `csharp_{hostname}_{pid}`，lang=`csharp`。关停自动注销。
- **可见范围取决于同一 Redis 实例+库**：本项目默认连 NestJS 那套 Redis（dev 端口 46379/db0）。若要与 Go/Rust 在监控里互相看见，需把它们指向同一 Redis 实例与 db。

## 定时任务

`JobSchedulerService`（HostedService）每 10s 扫 `sys_job` 表（status='0'），到点的任务用 **Redis 分布式锁**（`SET NX PX90000`，锁 key `qadmin:lock:cron:{jobId}:{分钟桶}`，靠 TTL 过期不主动释放，与 NestJS/Go/Rust cron 互斥契约一致）抢占执行，多后端**全局只跑一次**，结果写 `mon_job_log`。基座无业务处理器，`invoke_target` 命中空注册表时记日志说明（保留调度骨架，业务后端可在 `JobSchedulerService.Handlers` 注册）。`DisableCron=true` 可关。

## 端口 / 前缀

| 项 | dev |
|----|-----|
| 端口 | 9611 |
| API 前缀 | `/api-cs` |
| Swagger | http://localhost:9611/api-cs/swagger |

## 本地开发

前置：装 .NET 10 SDK；MySQL/Redis + 种子用仓库根 `npm run setup` 一键起（仓库根执行）。

```bash
cd servers_ref/server_csharp
# appsettings.Development.json 已随仓库提供，dev 默认 JwtSecret 已是 qadmin-dev-shared-jwt-secret，
# 与 server/.env.development 的 JWT_SECRET 一致，开箱即可与 NestJS 互验 token

dotnet restore
APP_ENV=Development dotnet run            # 或 dotnet watch run
```

> 配置按 `APP_ENV` 选 `appsettings.<Env>.json`（默认 Development）。`appsettings.Development.json` 与 `appsettings.Production.json` 均随仓库提交：dev 已填好可直接用；prod 是 `CHANGE_ME` 占位模板（不含真实凭据），部署时填真实 Db/Redis/JwtSecret 或用 `App__`/`Db__`/`Redis__` 环境变量覆盖（见根 `CLAUDE.md` 的发布约定）。`JwtSecret` 留空启动会直接失败（禁回退默认值）。

默认管理员：`admin` / `admin123`（来自共享种子）。

## 生产（Docker 发布）

C# 不产原生二进制，**统一用 Docker 发布**（见根 `CLAUDE.md` 的发布约定）。本目录已带完整发布链：

- `Dockerfile`：多阶段 `dotnet publish` → `aspnet` 运行时（非 root + HEALTHCHECK），默认端口 9612、`/api-cs`。
- `appsettings.Production.json`：随仓库提交的 **`CHANGE_ME` 占位模板**（不含真实凭据），部署时在目标机填真实值或用环境变量覆盖。
- `deploy.sh`：目标机部署脚本（蓝绿切换 + 健康检查 + 失败回滚），与 `server_go/deploy.sh` 同构；用法 `bash deploy.sh qadmin_csharp <TAG> production <image|source>`。
- `Jenkinsfile`：Jenkins 流水线（`ENV`=production、`MODE`=source/image，默认 source，SSH Server 名 `us_1`，镜像名 `qadmin_csharp`）；默认打 `src_bundle.tar.gz + deploy.sh` 到目标机 `/data/docker/qadmin/csharp/` 后远端 `docker build`，切到 image 时才走本机构建镜像 → `docker save | zstd` → 传 `.tar.zst + deploy.sh`。

手工构建/运行：

```bash
cd servers_ref/server_csharp
docker build -t qadmin_csharp:1 .
# 把填好的 appsettings.Production.json 放到目标机 /data/docker/qadmin/csharp/，运行时挂载或用 App__/Db__/Redis__ 覆盖
```

密钥/连接串不进镜像，运行时挂载 `appsettings.Production.json` 或用层级环境变量（`Db__Host`/`Redis__Host`/`App__JwtSecret` 等）注入。`JwtSecret` 各后端生产环境必须填同一值，否则跨后端 token 互验失败。容器/服务名：`qadmin_csharp`。

## 目录结构

```
server_csharp/
├── Program.cs                     # 引导：配置/日志/DI/管道/worker/job/banner
├── appsettings.*.json
├── src/
│   ├── config/                    # AppConfig POCO
│   ├── common/                    # 响应壳/异常/分页/时间/加密/JSON/路由前缀/当前用户
│   ├── infrastructure/            # db(SqlSugar) / redis(keys,lock,auth_cache) / jwt / worker
│   ├── middleware/                # jwt 鉴权 + 权限/数据权限/防重提交/操作日志/限流/请求日志
│   ├── entities/                  # SqlSugar 实体（sys_/mon_ 表名，对齐共享 init.sql）
│   └── modules/
│       ├── login/                 # 登录/鉴权/验证码/getInfo/getRouters
│       ├── system/                # user/role/menu/dept/post/dict/config/notice
│       └── monitor/               # server/cache/dashboard/online/worker/operlog/logininfor/job
```

## 已实现模块（全量对齐 NestJS）

- **login**：登录/登出/验证码/getInfo/getRouters
- **system**：user、role、menu、dept、post、dict、config、notice(通知公告)、notify(站内信)、sensitive-word(敏感词)、i18n、sms、mail、social(社交登录)、tenant + tenant-package(多租户)
- **monitor**：server、online、job(+调度器/分布式锁)、operlog、logininfor；另含 Go 扩展 cache/database/resource/worker(NestJS 无，保留)
- **infra**：api-log(访问/错误日志 + 全量拦截器 + 定时清理)、file(存储配置/上传/记录/静态访问)
- **common**：upload(通用上传)
- **tool**：gen(代码生成器)
- **WebSocket**：`/ws`（query token JWT 认证，notify 实时推送）
- **worker 注册**：`qadmin:workers`（lang=csharp）

共 30 控制器 / 219 端点 / 32 实体。

## 已知限制 / 需注意

- **未编译验证**：环境约定不自行 build，请在 Windows `dotnet restore && dotnet build` 跑通并修少量盲写编译错。
- **mail 465 端口**：`System.Net.Mail.SmtpClient` 仅支持 STARTTLS(587)，不支持隐式 SSL(465)；若用 465 账号需换 MailKit。
- **多租户横切隔离未做**：tenant 模块 CRUD 已实现，但其它模块查询未按 `tenant_id` 过滤（基座按单租户平台 `tenantId=0` 处理，与 Go/Rust 一致）。
- **api-access-log 默认开启**：每请求落库（fire-and-forget），可用 env `API_ACCESS_LOG_ENABLE=false` 关闭。
- **WebSocket / 敏感词 trie / monitor worker**：均为单实例内存态，多实例需自接 Redis 广播（与 NestJS 注释一致）。
- **tenant/register 限流**：NestJS 是 per-route 5次/分；C# 全局限流 120/60s，未做 per-route 覆盖。
- **social OAuth / sms 第三方 HTTP**：按各 client/渠道配置实现，需真实凭据联调。
- **gen 生成**：与 NestJS 一致是写盘返回路径（非 zip 下载）。
- 监控 server/cache/database/resource/worker 的部分系统指标跨平台尽力采集，不可用处给占位值。

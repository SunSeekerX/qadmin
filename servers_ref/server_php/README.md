# server_php

系统管理后台基座 PHP 版。Webman(Workerman) + illuminate/database + illuminate/redis(predis)。

与 `server`(NestJS) / `server_go` / `server_rust` / `server_py` **同构、共库**：共享同一 MySQL + Redis，作为常驻 worker 一起运行。实现以 NestJS 为功能权威、以 **server_py（Python 同构端）为最近移植模板**（同为非 Go 非 Node 的常驻 worker，处境一致）。

## 共存模型（关键）

- **session / 缓存 / 验证码 / 在线 / 配置 / 字典**：逐字对齐 NestJS `sys_redis_keys.ts` 的 **`qadmin:` 全前缀** key（`qadmin:admin:token:{uid}`、`qadmin:sys:config:{key}`、`qadmin:captcha:{uuid}`，snake_case 段名），与 NestJS / server_py 共享运行态。详见 `app/common/RedisKeys.php`（[人工决策-2026-06-28 19:17:54] 统一全前缀）。
- **worker 注册表**：用 **Go/Rust/Python 方案** key（`qadmin:workers` Hash + `qadmin:worker:{id}:heartbeat`），本端注册为 `php_{hostname}_{pid}`，监控页与各语言 worker 一起显示。
- **JWT**：HS256，claims `{userId, pv, sid, tenantId}`，与 NestJS/Python 同密钥跨端验签（开发兜底密钥 `qadmin-dev-shared-jwt-secret`，与 NestJS dev 一致；生产 `JWT_SECRET` 必填 fail-fast）。
- **密码**：纯 bcrypt（salt 字段留空）。
- **定时任务**：分布式锁调度，锁 key `qadmin:lock:cron:{name}:{unixMinute}`（SETNX PX 90s），跨端恰好执行一次（NestJS 需配套从 Bull 改造，见根 CLAUDE 决策 A）。

## 端口 / 前缀

| 环境 | 端口 | 前缀 |
|------|------|------|
| development | 9911 | `/api-php` |
| production | 9912 | `/api-php` |
| production_hk | 9913 | `/api-php` |

## 本地开发

**前置依赖**：PHP 8.1+，扩展 `pdo_mysql` / `curl`（sms/social/nav HTTP）/ `mbstring` / `openssl`（mail SMTP+TLS、字段加密）/ `json`，导出用的 phpspreadsheet 另需 `zip`（`composer install` 会自动校验缺啥）；Composer 本体。可选 `aws/aws-sdk-php`（仅 infra/file 用 S3 时，本地存储无需）。全部 Composer 库依赖见 `composer.json`，`composer install` 一次拉齐。

```bash
# 1. 装依赖（composer.json 已写好；依赖由你安装）
composer install

# 2. 起共享 MySQL + Redis 并导入种子（仓库根执行）
#    发布即全新：唯一初始化源是 server_data/shared/mysql/init.sql（已含全部表 + 种子，无增量迁移）
#    在仓库根执行：npm run setup（起容器 + 灌种子，需 Node + Docker）

# 3. .env.development 已随仓库提供，端口对齐 server 的 docker compose（DB 43306 / Redis 46379）

# 4. 启动（常驻；含 HTTP worker + worker_registry + job_scheduler 后台进程）
php start.php start          # 前台
php start.php start -d       # 守护进程
```

启动后：API 在 `http://localhost:9911/api-php`，健康检查 `GET /api-php/`。worker_registry 进程会把本端注册进 `qadmin:workers`，在监控页与 Go/Rust/Python 一起显示。

## 部署

统一 **Docker 镜像发布**（[人工决策-2026-06-29 13:34:52]，对齐 java/go），单一链路：

- **镜像**：本目录 `Dockerfile`（`php:8.3-cli` + Workerman 扩展，多阶段/非 root/HEALTHCHECK）；生产端口默认 `9912`（`prod_hk` 9913），前缀 `/api-php`，端口由 `SERVER_PORT` 驱动。
- **CI/CD**：`Jenkinsfile` image/source 双模式（`MODE=image` Jenkins 构建镜像 zstd 压缩发布 / `MODE=source` 传源码目标机 `docker build`）→ 传输到目标机（SSH Server 名 `us_1`、目录 `/data/docker/qadmin/php/`）→ `deploy.sh` 执行 `docker load`/`build` + `docker run --network=host --env-file .env.<env>` + 健康检查失败 rename 回滚 + 保留近 3 版镜像。
- **凭据**：`.env.<env>`（含 JWT/DB/REDIS）不进镜像、不经 Jenkins 传输，首次部署手动放到目标机 `/data/docker/qadmin/php/`，`--env-file` 注入；生产 `JWT_SECRET` 必填。
- **共享目录**：上传挂载 `/data/docker/qadmin/shared/uploads`（多后端共享，nginx 直接 serve）。

> 发布约束见仓库根 `CLAUDE.md` 的“qadmin 开发与部署约定”，操作入口为本目录 Jenkinsfile/deploy.sh。

## 目录结构

```
app/
├── common/            # 跨切面契约（= NestJS src/common）：Result/ApiException/Jwt/Crypto/RedisKeys/DistributedLock/Tree/Pagination/Env + attributes/
├── middleware/        # = NestJS 守卫+拦截器：Auth/Permission/DemoEnv/RepeatSubmit/DataScope/OperationLog/AccessLog（反射读 attributes）
├── process/           # 常驻后台进程：WorkerRegistry（注册+心跳+快照）、JobScheduler（分布式锁 cron）
└── modules/           # 按 NestJS 结构分模块
    ├── login/         # 登录/登出/验证码/getInfo/getRouters
    ├── system/        # user/role/menu/dept/dict/config/post/notice（建设中）
    └── monitor/       # log/online/server/cache/database/resource/worker（建设中）
config/                # Webman 配置
```

> 命名：Webman/PSR-4 要求类文件名 = 类名（StudlyCase），故目录小写、类文件 StudlyCase——这是框架强约束，与通用「文件名小写下划线」规则的一处取舍。

## 实现进度

- [x] 脚手架 + 配置层
- [x] 基础设施 app/common（响应/异常/JWT/加密/Redis key 注册/分布式锁/树/分页/attributes）
- [x] 中间件栈（i18n/限流/访问日志+API日志/鉴权/租户/权限/演示环境/防重提交/数据权限/操作日志）
- [x] worker 注册进程 + cron 调度器 + 资源采集进程 + DB 保活
- [x] 登录模块（认证闭环）
- [x] system 核心 CRUD（user/role/menu/dept/dict/config/post/notice）
- [x] monitor（log/online/server/cache/database/resource/worker/job 管理+jobLog）
- [x] NestJS job 从 Bull 改造为分布式锁调度（决策 A，NestJS 端 Bull 已移除）
- [x] 额外模块（tenant/sms/mail/social/notify/i18n/sensitive_word/file/api_log/gen/nav）
- [x] 全局限流 + 最小 swagger(/swagger-ui) + phpunit 纯函数单测 + 部署脚本(deploy.sh/Jenkinsfile)
- [ ] 运行级联调（需装依赖启动后验证；本端从未实际编译/运行）

148 个 PHP 文件 / 243 条路由。各模块实现全量对齐 NestJS（权威语义看 `../../server/src`，端点全集见 `../../server_go/internal/base/routes.go`）。

### 已知未尽（需外部条件或刻意取舍）

- **运行级验证**：未装依赖、未 `php -l`、未启动、未联调（环境无 php）。
- **多租户隔离**：机制已接入（TenantMiddleware + TenantClause，5 张隔离表已挂），裸机本地默认 `TENANT_ENABLE=false`（dev 容器经 compose 覆盖为 `true`）。共享 `init.sql` 的隔离表（sys_user/sys_role/sys_dept/sys_post/sys_notice）已带 `tenant_id` 列，置 `true` 即可启用，无需额外迁移。Go/Rust 无租户感知。
- **外部集成**：sms(aliyun/tencent 签名)/mail(SMTP)/social(OAuth) 港到 HTTP 边界，需真实凭证验证；file 的 S3 需 `aws/aws-sdk-php`（本地存储无需）。
- **前端切换**：`server_admin_ui` 的 vite 代理目前指向 NestJS；调 PHP 需加 `/api-php` → PHP 端口(开发 9911) 的代理。
- **gen 产物落地**：生成的是 Vue + PHP(Webman) 模板，落到 `app/modules/<m>/<biz>/` 后由现有 route glob 自动挂载。
- **L1 内存缓存 + Pub/Sub 失效**：刻意不做，dict/config 走 L2 Redis 写穿+TTL（跨端一致正确；加 L1 需跨端 Pub/Sub 频道契约，得不偿失）。
- **WebSocket**：NestJS 里本就是注释掉的可选模块，未做。
</content>

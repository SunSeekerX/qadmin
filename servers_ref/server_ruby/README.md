# server_ruby —— qadmin Rails 7 (API-only) 后端（全量对齐 NestJS）

与 NestJS 真值源**共库部署**：共享同一个 MySQL + Redis，登录态互通。判据是与 NestJS 互相读得到 token/权限缓存。

技术栈：Rails 7 (API-only) + ActiveRecord（仅查询层，禁 association/关系映射）+ redis + jwt + bcrypt。
worker lang 标签：`ruby`。最接近的参考实现：`servers_ref/server_php`。

目录组织按 Rails 惯例扁平铺（`app/controllers`、`app/models`、`app/services`、`app/lib`），不强套 NestJS 的嵌套 module 文件夹；端点/权限串/Redis key/i18n 错误码逐字对齐 NestJS 真值源。

## 已实现（全量对齐 NestJS）

模块覆盖（控制器/服务逐字对齐 NestJS 端点 + 权限串）：

- **登录**：captchaImage / check-captcha-required / login / logout / getInfo / getRouters
- **system**：user（含个人中心 profile/updatePwd/avatar）/ role / menu / dept / config / dict / post / notice / tenant / tenant-package / i18n / mail / sms / notify / social / sensitive-word；RBAC 守卫 + dataScope + 平台超管守卫
- **monitor**：job + cron 分钟桶锁调度 / online 强退 / operlog / logininfor / worker 集群 / cache 缓存监控 / server / dashboard / database 自省 / clickhouse（含 schema-snapshot）/ diagnostics / diag（AI 通道）/ resource
- **tool/gen**：代码生成器（从 DB schema 产 Vue + Ruby 骨架）
- **infra**：api-log（访问/错误）/ file（本地存储）
- **biz**：nav 导航 / isay 随言 / proxy_pool 代理池（CRUD + 健康检查 + 质量检测 + 压测 SSE + TLS 指纹 + ClickHouse 统计）
- **通用**：common/upload 文件上传

`prefix` = `API_GLOBAL_PREFIX`（dev 默认 `/api-ruby`）。

## 跨后端契约对齐点（逐字）

- **Redis key**：`app/lib/redis_keys.rb` 全 `qadmin:` 前缀 + snake_case 段名，逐字对齐 NestJS `sys_redis_keys.ts`
- **版本号原子初始化**：首登用 Lua `SET NX + GET`（`LoginService::VERSION_LUA`），首次=1、已存在读回不覆盖
- **JWT**：HS256，payload `{userId, pv, sid, tenantId, iat, exp}`，secret=`JWT_SECRET`（dev 默认 `qadmin-dev-shared-jwt-secret`），`expiresIn=TOKEN_PERIOD`，`sid`=uuid 去横线前 12 位
- **bcrypt**：round 10（标准 `$2a/$2b`，与 NestJS bcryptjs 互验）
- **信封**：成功 `{code:200,msg,...}`；失败 `{code,msg,errCode?}`，code∈{200,400,401,403,500}，401/500→HTTP 200、403/400→HTTP=code
- **错误码 + catalog**：`app/lib/i18n_catalog.rb`，语义码→catalog key→status 逐字对齐 NestJS `error_code.ts`/`locales.ts`（zh-CN + en-US）
- **worker 注册**：`qadmin:workers` Hash，value JSON `{lang:'ruby',pid,hostname,startedAt,lastHeartbeat}`，心跳 `qadmin:worker:{wid}:heartbeat` PX 30000、每 10s 续期

## 配置单一入口

所有环境变量只在 `app/lib/env.rb` 读取，业务代码从 `Env.xxx` 取。缺关键项（`DB_HOST/DB_USER/DB_DATABASE/REDIS_HOST/JWT_SECRET`）fail-fast。进程 TZ 强制 UTC。

## 本地开发（容器，本机零 Ruby 工具链）

前置：先在仓库根起 dev 栈 `npm run up`（或 `npm run setup`）。

```sh
cd servers_ref/server_ruby
make dev-build   # 构建镜像
make dev-up      # 启动（:10011，接入外部网络 qadmin_dev_default，连服务名 mysql/redis）
make dev-logs    # 跟随日志
make dev-down    # 停止
```

验证登录（admin/与种子库一致的密码）：

```sh
curl -s -X POST http://127.0.0.1:10011/api-ruby/login \
  -H 'Content-Type: application/json' -H 'tenant-id: 0' \
  -d '{"username":"admin","password":"<seed-password>"}'
# 期望 {"code":200,"msg":"Ok","token":"..."}，该 token 应能被 NestJS getInfo 验证
```

## 本机直跑（非容器）

需本机装 Ruby 3.3 + MySQL/Redis 客户端可达：

```sh
bundle install
RUN_WORKER_REGISTRY=true bundle exec puma -C config/puma.rb
```

`.env.development` 提供本机直跑默认值（连宿主端口）。

## 已知缺口（合理 knownGap，与其他新增后端一致）

- **Excel 导入/导出未实现**：各模块的 `/export` 端点（user/role/post/config/dict/job/operlog/logininfor 等）+ user 的 `importTemplate`/`importData` 依赖 Excel 库，参考实现统一不做
- **CPU profiling 未实现**：diagnostics 的 `cpu-profile` 仅 NestJS/Go/Rust（PROFILEABLE_LANGS）支持；本端 diag 通道走 index/report/realtime，采样指令指向本端时返回「不支持采样」结构（不伪造）
- **ClickHouse schema-diff/execute-ddl 未实现**：DDL 文件解析 + 库实际 schema 漂移比对（NestJS `mon_clickhouse.service` 951 行含 SQL parser）未移植；其余 CH 端点（tables/columns/data/create-sql/ddl-content/schema-snapshot）完整，CH 弱依赖不可用时抛 503 降级
- **worker trends 趋势采样未实现**：无 EL/GC 采样，`monitor/worker/trends` 返回空对象
- **代理转发运行态引擎未承载**：Ruby 不承载流量，proxy 的 per-context 滑动窗口/熔断/路由表为空（context-stats 返回空 stats）；SOCKS 代理健康/质量检测标准库不支持，记 fail
- **文件存储仅 local**：S3/FTP/SFTP 后端抛「暂未实现」，用 local
- **短信发送器**：debug/http/aliyun/tencent 之外的渠道返回提示错误
- **dev 热重载**：当前 Dockerfile.dev 直接起 puma，改代码需 `make dev-restart`
- **swagger 文档未提供**


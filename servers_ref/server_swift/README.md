# qadmin — Swift (Vapor 4) 后端

qadmin 多后端基座的 Swift 实现，与 NestJS 真值源**共库部署**：共享同一个 MySQL + Redis，能与 NestJS / Go / Rust 等后端**互相读到登录态**。本目录当前是「登录垂直切片」可运行骨架。

技术栈：Vapor 4 + MySQLKit/SQLKit（raw SQL，不用 Fluent 关系映射）+ JWTKit（HS256）+ Bcrypt（Vapor 自带）+ RediStack。

## 跨后端契约（与 NestJS 逐字对齐，命门）

- **Redis key**：全 `qadmin:` 前缀、snake_case 段名，见 `Sources/App/RedisKeys.swift`，逐字对齐 `server/src/modules/sys_redis_keys.ts`
- **JWT**：HS256，payload `{ userId, pv, sid, tenantId, exp, iat }`，secret=`JWT_SECRET`（dev 默认 `qadmin-dev-shared-jwt-secret`）
- **版本号原子初始化**：首登用 `EVAL "redis.call('SET',KEYS[1],ARGV[1],'NX'); return redis.call('GET',KEYS[1])"`，保证首次=1、已存在读回不覆盖
- **密码**：bcrypt（`$2a/$2b`，round 10），`Bcrypt.verify(明文, hash)` 与 NestJS bcryptjs 互验
- **信封**：成功 `{code:200,msg,...平铺}`，失败 `{code,msg,errCode?}`；`code∈{200,400,401,403,500}`，401/500→HTTP 200，403/400→HTTP=code
- **i18n 错误码**：见 `Sources/App/I18nCatalog.swift`，errCode→catalog key→status 逐字对齐 NestJS
- **worker**：注册到 `qadmin:workers`，workerId=`swift_{hostname}_{pid}`，lang=`swift`，心跳 PX30000 每 10s 续

## 已实现端点（登录垂直切片）

`prefix` = `API_GLOBAL_PREFIX`（dev 默认 `/api-swift`）

| 方法 | 路径 | 说明 |
|------|------|------|
| GET  | `{prefix}/captchaImage` | SVG 算术验证码（仅当该 IP 失败≥3 才下发） |
| GET  | `{prefix}/check-captcha-required` | 登录页据此决定是否显示验证码 |
| POST | `{prefix}/login` | 账号密码登录 → 校验租户/验证码 → bcrypt → 原子版本号 → 签 JWT → 写 session → 回填权限缓存 → `{token}` |
| POST | `{prefix}/logout` | 从 Authorization 取 token → 删 session |
| GET  | `{prefix}/getInfo` | JWT 守卫 → `{user, roles, permissions}` |
| GET  | `{prefix}/getRouters` | JWT 守卫 → 菜单树（包在 `data`） |
| GET  | `/` | 根健康检查（免前缀、免鉴权） |

## 目录结构

```
Sources/App/
  Env.swift                 环境变量单一入口（fail-fast）
  RedisKeys.swift           Redis key 注册表（契约）
  JWTPayload.swift          JWT payload + 签发/校验
  I18nCatalog.swift         i18n catalog + 错误码注册表 + BizError
  configure.swift           bootstrap（DB/Redis/中间件/worker/路由）
  routes.swift              路由注册
  entrypoint.swift          @main 进程入口
  Models/                   行映射 struct / 响应信封 / RouterVO
  Services/                 Database/User/Menu/Tenant/Redis/Captcha/Login/Worker
  Controllers/LoginController.swift
  Middleware/               JWTGuard / EnvelopeErrorMiddleware
```

## 本地开发（Docker，推荐 — Windows 本机装 Swift 困难）

```bash
# 1. 先起 dev 栈（仓库根，含 MySQL+Redis+ClickHouse + 灌种子）
cd ../../ && npm run setup   # 或 npm run up

# 2. 起本后端 dev 容器（容器内编译运行，本机零 Swift 工具链）
cd servers_ref/server_swift
make dev-build    # 首次构建镜像
make dev-up       # 启动
make dev-logs     # 跟随日志，等待编译完成 + 监听 10111

# 改源码后重编：make dev-restart
# 改依赖（Package.swift）后：make dev-rebuild
```

容器接入已存在的外部网络 `qadmin_dev_default`，连 `mysql:3306` / `redis:6379`（dev 栈服务名）。

验证（在仓库根 dev 栈起来后）：
```bash
curl http://127.0.0.1:10111/                      # {"code":200,...}
# 用 NestJS 同款 admin/admin123 登录（需带 tenant-id 头，TENANT_ENABLE=true）
curl -X POST http://127.0.0.1:10111/api-swift/login \
  -H 'Content-Type: application/json' -H 'tenant-id: 0' \
  -d '{"username":"admin","password":"admin123"}'
```
登录拿到的 token 应能被 NestJS 的 `getInfo` 直接验证（共享 Redis + 同 JWT 密钥）。

## 本机直跑（已装 Swift 工具链时）

```bash
set -a; source .env.development; set +a
swift run App
```

## 已实现 / 待补

已实现：6 个登录端点、JWT 签发+状态化校验守卫、bcrypt、原子版本号、单/多会话、验证码门控、租户校验、权限/角色缓存回填、菜单路由树构建、i18n 信封、worker 注册+心跳。

待补（骨架未做，留待完整移植）：
- online session 的 SCAN 精确删除（当前只删旧单键，登出/覆盖场景够用）
- 登录日志落 `mon_logininfor` + online 记录写 `qadmin:admin:online:{uid}:{sid}`
- 其余 system/monitor 模块（user/role/menu/dept CRUD、在线列表聚合、cron 调度）
- 多业务时区日界、ClickHouse 分析、生产 Dockerfile

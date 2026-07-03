# qadmin server_c

libmicrohttpd 手搓的 qadmin 后端。当前源码已按 NestJS / server_cpp 的目录分层对齐为 `common + modules + modules_biz + worker`，与 NestJS 真值源共库部署：共享同一个 MySQL + Redis，能与 NestJS 互相读到登录态。

全手搓，无高层框架生态：

| 关注点 | 库 |
|--------|-----|
| HTTP server | libmicrohttpd |
| Redis | hiredis |
| MySQL | libmysqlclient |
| JWT HS256 | libjwt |
| 密码 bcrypt | libbcrypt |
| JSON | cJSON |

worker lang 标签：`c`（注册进 `qadmin:workers` 时 `c_{hostname}_{pid}`）。

## 目录结构

```
src/
  main.c            bootstrap：env→db/redis→后台线程→起 MHD daemon，POST body 累积 + 分发
  handlers.h        全量 register_*_routes 声明 + auth_guard/后台线程入口
  router.h/.c       method+path 分发；公开端点直连，其余按模块注册器接入
  common/           通用能力：env/db/redis/http/jwt/i18n/authz/time/zip
  modules/
    login/          login / logout / captcha / getInfo / getRouters
    system/         user/role/menu/dept/post/notice/config/dict/... 等系统模块
    monitor/        online/logininfor/operlog/job/database/cache/dashboard/... 监控模块
    infra/          api_log / file
    tool/           gen
    common/         common/upload
  modules_biz/
    nav/            导航
    isay/           随言
    proxy_pool/     代理池
  worker/           worker 注册 + pthread 心跳线程
```

完整路由分发与模块挂载以 `src/handlers.h`、`src/router.c` 和各模块文件头注释为准。

## 登录与共享登录态链路

| Method | Path | 说明 |
|--------|------|------|
| POST | `{prefix}/login` | 账号密码登录：租户校验 → 失败计数闸门 → bcrypt → 原子版本号 → 签 JWT → 写 session(单/多会话) → 回填权限缓存 → 返回 `{token}` |
| POST | `{prefix}/logout` | 从 Authorization 取 token，删 session（单/多会话 + online） |
| GET | `{prefix}/captchaImage` | 仅当该 IP 失败达阈值才下发 SVG 数学验证码 |
| GET | `{prefix}/check-captcha-required` | 返回 `{captchaRequired}` |
| GET | `{prefix}/getInfo` | JWT 守卫 → `{user, roles, permissions}` |
| GET | `{prefix}/getRouters` | JWT 守卫 → 菜单树 |

`prefix` = `API_GLOBAL_PREFIX`（默认 `/api-c`）。

## 跨后端契约对齐（与 NestJS 共享登录态的命门）

- Redis key 全 `qadmin:` 前缀 snake_case 段名，逐字对齐 `server/src/modules/sys_redis_keys.ts`
- 版本号原子初始化用与 NestJS 等价的 Lua：`SET NX; GET`
- JWT HS256，payload `{userId, pv, sid, tenantId}` + iat/exp；secret 默认 `qadmin-dev-shared-jwt-secret`
- bcrypt 标准 `$2a/$2b`（与 NestJS bcryptjs 互验）
- 响应信封 `{code, msg, errCode?}`，code∈{200,400,401,403,500}，401/500→HTTP200、403/400→HTTP=code
- i18n 错误码注册表 + zh-CN/en-US catalog 逐字对齐 `error_code.ts` / `locales.ts`
- worker 注册到 `qadmin:workers`，lang=`c`，心跳 key PX 30s（10s 续期）

## 本地开发（Docker，推荐）

本机零 C 工具链，容器内 gcc 编译 + 运行。前置：先起仓库根 dev 栈。

```bash
# 仓库根：起 MySQL+Redis+ClickHouse + 灌种子
npm run setup        # 或已起过用 npm run up

# server_c 目录：
make dev-up          # 构建镜像 + 起容器（容器内 make 编译后运行）
make dev-logs        # 跟随日志
make dev-restart     # 改代码后重编重起
make dev-rebuild     # 依赖变更后重打镜像
```

容器监听 `127.0.0.1:10311`，连容器内 `mysql:3306` / `redis:6379`（接外部网络 `qadmin_dev_default`）。

## 本地开发（直接编译，需自备依赖）

```bash
# Debian/Ubuntu 装依赖（libjwt/libbcrypt 见 Dockerfile.dev 源码编译步骤）
sudo apt install build-essential libmicrohttpd-dev libhiredis-dev \
     default-libmysqlclient-dev libcjson-dev

export $(grep -v '^#' .env.development | xargs)
make all
./build/qadmin_c
```

## 生产交付

标准路径 Jenkins + Docker（对齐其它参考后端）：生产 `Dockerfile`（debian:bookworm 多阶段编译 → slim runtime，非 root + HEALTHCHECK）+ `Jenkinsfile`（ENV=production/production_hk、MODE=source/image）+ `deploy.sh`（蓝绿 + 健康检查 + 回滚），配置 `.env.${ENV}` 常驻目标机 `/data/docker/qadmin/c/`、`--env-file` 注入。生产默认端口 10312。

也可编译原生二进制 `build/qadmin_c` 拷到目标机直接跑（环境变量配置见 `.env.development`）。

## 验证（与 NestJS 共享登录态）

```bash
# 用 server_c 登录拿 token（用户名 admin；密码为 init.sql 种子 hash 对应明文，与其它后端一致）
curl -X POST http://127.0.0.1:10311/api-c/login \
  -H 'Content-Type: application/json' -H 'tenant-id: 0' \
  -d '{"username":"admin","password":"<seed-password>"}'

# 拿 token 调 NestJS 的 getInfo（端口/前缀按 NestJS 部署），应能识别 → 证明共享登录态
```

种子超管账号 `admin`，密码为 init.sql 中 hash 对应明文（与所有后端共用同一份种子）。

## 已知缺口

当前剩余降级/未实现点分散标在各模块源码头注释中的 `knownGap` / `knownGaps`，例如：

- `modules/monitor/clickhouse.c` 的 ClickHouse 弱依赖 503 降级
- `modules_biz/proxy_pool/` 下健康检查 / 压测 / CH 统计的占位或降级路径
- `modules_biz/nav/nav.c` 的外部 HTTP 探测相关降级

以当前源码注释和 `src/handlers.h` 为准，不再维护一份容易过期的手工清单。

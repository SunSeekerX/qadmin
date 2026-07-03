# server_cpp（Drogon / C++17）

qadmin 管理后台 API 的 C++ 参考实现，与 NestJS 真值源**共库部署**（共享同一 MySQL + Redis），
可与 NestJS/Go/Rust/C# 等后端**互相读到登录态**。本轮交付的是「登录垂直切片」可运行骨架。

技术栈：Drogon（自带 HTTP + DbClient raw SQL + Redis client + jsoncpp）+ jwt-cpp（JWT HS256）+ libbcrypt（bcrypt 校验）。

worker 语言标签：`cpp`。API 前缀：`/api-cpp`（对齐 `/api-cs` `/api-py`）。dev 端口：`10211`。

## 已实现（登录切片）

- `GET  /api-cpp/captchaImage`：仅当该 IP 登录失败达阈值(≥3/1h)才下发 SVG 算术验证码，否则 `{captchaEnabled:false}`
- `GET  /api-cpp/check-captcha-required`：返回 `{captchaRequired}`
- `POST /api-cpp/login`：账号密码登录 → 查 `sys_user`(del_flag='0' status='0' + 租户) → bcrypt 校验 → 失败计数门控验证码 → 原子版本号 → 签 JWT → 单/多会话写 session → getInfo 回填权限缓存 → `{token}`
- `POST /api-cpp/logout`：从 Authorization 取 token → 删 session（单/多会话兼容）
- `GET  /api-cpp/getInfo`：JWT 守卫 → `{user, roles, permissions}`，并回填 Redis 缓存
- `GET  /api-cpp/getRouters`：JWT 守卫 → 菜单树（`{data:[...]}`）

## 已实现（system RBAC 核心）

- **权限守卫**：每端点 handler 入口调 `Authz::checkPermission`（读 `qadmin:admin:permissions:{uid}` 缓存判 god-mode `*:*:*` + OR/AND 匹配权限串），缓存缺失→401，不足→暂无权限（`src/services/Authz.h`）
- **数据权限**：`Authz::dataScope`（读 `qadmin:admin:roles`/`dept_id` 缓存，按角色 `data_scope` 拼 WHERE 片段，别名白名单正则校验防注入，字节级复刻 NestJS setDataScope）；接入 user/list、user/export、dept/treeselect
- **用户**：`GET list`(数据权限 userAlias=user2)/`GET /`(下拉)/`GET {userId}`/`POST`/`PUT`/`DELETE {userIds}`/`PUT resetPwd`/`PUT changeStatus`/`GET authRole/{userId}`/`PUT authRole`
- **角色**：`GET list`/`GET {roleId}`/`POST`/`PUT`/`DELETE {roleIds}`/`PUT dataScope`/`PUT changeStatus`/`GET authUser/allocatedList`/`GET authUser/unallocatedList`/`PUT authUser/cancel`/`PUT authUser/cancelAll`/`PUT authUser/selectAll`
- **菜单**：`GET list`/`GET {menuId}`/`GET list/exclude/{menuId}`/`POST`/`PUT`/`DELETE {menuId}`/`GET treeselect`/`GET roleMenuTreeselect/{roleId}`（mpath 物化路径维护）
- **部门**：`GET list`/`GET {deptId}`/`GET list/exclude/{deptId}`/`POST`/`PUT`/`DELETE {deptId}`/`GET treeselect`(数据权限)/`GET roleDeptTreeselect/{roleId}`（mpath 物化路径 + 租户隔离）
- **关联表读写**：sys_user_role/sys_user_post/sys_role_menu/sys_role_dept 均 delete+批量 insert（一条 SQL，无循环逐条）
- **超管保护**：user_id=1 账号、role_key='admin'/role_id=1 角色受保护，禁停用/改角色/删除/分配
- **缓存失效**：角色/菜单/数据权限/用户状态变更后 `SessionCache::clearUser(s)`（删登录态缓存 + SCAN 清在线 session + version 自增强制重登）

## 跨后端契约对齐（逐字）

- **Redis key**：全 `qadmin:` 前缀 + snake_case 段名，集中注册在 `src/RedisKeys.h`（对齐 NestJS `sys_redis_keys.ts`）
- **版本号原子初始化**：`EVAL "redis.call('SET',KEYS[1],ARGV[1],'NX'); return redis.call('GET',KEYS[1])" 1 key 1`（`RedisUtil::initVersion`）
- **JWT HS256**：payload `{userId,pv,sid,tenantId,iat,exp}`，secret=`JWT_SECRET`（dev 默认 `qadmin-dev-shared-jwt-secret`），expiresIn=`TOKEN_PERIOD`（`src/JwtUtil.h`）
- **bcrypt**：标准 `$2a/$2b` round 10，`compare(明文, hash)`（`src/BcryptUtil.h`，与 bcryptjs 互验）
- **响应信封**：成功 `{code:200,msg,...平铺}`；失败 `{code,msg,errCode?}`；401/500→HTTP 200，403/400→HTTP=code（`src/Common.h`）
- **i18n 错误码**：注册表 + zh-CN/en-US catalog 逐字对齐 NestJS（`src/I18nCatalog.h`）
- **JWT 校验链**：验签+过期 → Redis token 在场 → pv==version → DB 回源 del_flag/status/tenant（`src/controllers/JwtAuthFilter.cc`）
- **worker 注册**：`qadmin:workers` Hash + 心跳 PX30000/10s 续期，lang=`cpp`（`src/worker/WorkerRegistry.h`）

## 目录结构

按模块组织，对齐 NestJS（`server/src/modules` + `modules_biz`）及其余参考后端。同一模块的 Controller/Service 平铺在该模块目录内（不再按层分 controllers/services）。CMake `GLOB_RECURSE src/*.cc` 自动递归收文件，新增模块目录无需改构建脚本。

```
main.cc                      入口：TZ=UTC、装配 DB/Redis、监听、cron、worker 启动
src/common/                  框架级横切：Env(单一入口) / RedisKeys / I18nCatalog / JwtUtil
                             BcryptUtil / RedisUtil / Common(信封) / CryptoUtil / SensitiveUtil
                             CronUtil / TimeUtil / DbUtil / Authz(权限+数据权限) / TreeBuilder / ZipWriter
src/shared/                  跨模块基础设施：ClickHouseClient
src/modules/login/           LoginController + AuthService + JwtAuthFilter(守卫) + CaptchaService
                             + SessionCache + RouterTree(扁平菜单→树)
src/modules/system/          user/role/menu/dept/post/config/dict/notice/i18n/mail/sms/social
                             /notify/sensitive_word/tenant/tenant_package/ui_pref（Controller+Service 平铺）
src/modules/monitor/         job/log/online/worker/cache/server/database/resource/dashboard
                             /clickhouse/diagnostics/diag（+ DiagProfileBus）
src/modules/tool/            GenController + GenService + GenTemplates + GenUtils（代码生成器）
src/modules/infra/           api_log（Controller/Service/Capture）+ file（Controller/Service/Storage/Mime）
src/modules/common/          CommonController（通用上传 /common/upload）
src/modules_biz/nav/         NavController + NavService
src/modules_biz/isay/        IsayController + IsayService
src/modules_biz/proxy_pool/  ProxyController + ProxyPoolService + ProxyHealthService
                             + ProxyStatsChService + ProxyStressService + TlsFingerprintService + ProxyRedisKeys
src/worker/WorkerRegistry.h  worker 注册 + 心跳
```

## 本地开发（Docker）

本机零 C++ 工具链，容器内 cmake 构建运行（Windows 本机装 Drogon 困难）。

```bash
# 1. 起 dev 栈（仓库根，含 MySQL+Redis+ClickHouse + 灌种子）
cd ../../ && npm run setup     # 或已起则 npm run up

# 2. 起本后端 dev 容器
cd servers_ref/server_cpp
make dev-build                 # 首次构建镜像（装 Drogon/jwt-cpp/libbcrypt）
make dev-up                    # 启动；容器内 cmake build 后运行
make dev-logs                  # 跟随日志
```

验证（admin/admin123，密码 hash 见 init.sql 种子）：

```bash
# 多租户开启时需带 tenant-id 头（系统租户 0）
curl -X POST http://127.0.0.1:10211/api-cpp/login \
  -H 'Content-Type: application/json' -H 'tenant-id: 0' \
  -d '{"username":"admin","password":"admin123"}'
# → {"code":200,"msg":"Ok","token":"..."}

curl http://127.0.0.1:10211/api-cpp/getInfo -H 'Authorization: Bearer <token>'
```

> 种子 admin 密码 hash 为 `$2b$10$NF3...`，与 NestJS 同源。实际明文以仓库 README/种子说明为准。

## 生产交付

标准路径 Jenkins + Docker（对齐其它参考后端，见 [人工决策-2026-07-03 13:26:21]）：生产 `Dockerfile`（drogon 官方镜像 Release 构建 → ubuntu:24.04 runtime + ldd 依赖拷贝，非 root + HEALTHCHECK）+ `Jenkinsfile`（ENV=production/production_hk、MODE=source/image）+ `deploy.sh`（蓝绿 + 健康检查 + 回滚），配置 `.env.${ENV}` 常驻目标机 `/data/docker/qadmin/cpp/`、`--env-file` 注入。生产默认端口 10212。

也可按 [人工决策-2026-06-29 12:48:41] 思路产原生二进制：`cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build`，
产物 `build/qadmin_cpp` 拷到目标机直接跑（需运行时有 Drogon/libbcrypt 动态库，或静态链接）。

## 已知缺口（待后续轮次补齐）

- `validTenant`（租户存在/停用/过期校验）已实现：登录经 `TenantService.validTenant`（系统租户恒合法，否则校验存在/未停用/未过期，过期按 UTC datetime 字符串比较），错误码 `TENANT_NOT_EXIST`/`TENANT_DISABLED`/`TENANT_EXPIRED`（后两者经 `bizErrorWith` 插值租户名）
- getInfo 缓存的 `qadmin:admin:roles` 当前写 roleKey 数组占位，非完整角色对象（NestJS 写 SysRole 对象数组）
- getRouters 未做「停用祖先裁剪」与「租户套餐菜单裁剪」（NestJS 有 not exists 子查询 + pruneTree）
- user VO 字段精简（仅 userId/userName/nickName/deptId），未含完整用户/部门/岗位/角色对象
- 登录日志 `mon_logininfor` 落库未实现（仅写在线 session 到 Redis）；monitor 的登录日志「查询管理」(list/clean/delete) 已实现，但日志写入仍待 login 切片补齐
- API 前缀写死在 controller 宏 `/api-cpp`，`API_GLOBAL_PREFIX` 环境变量当前不改变实际路由（Drogon 编译期注册）
- 仅实现登录切片 + system RBAC 核心(user/role/menu/dept) + mail/sms/social/notify/sensitive_word + **monitor 全量(job+cron 调度 / online 在线 + 强退 / operlog+logininfor 审计查询 / worker 集群聚合 / server 服务监控 / cache 缓存监控 / database 数据库浏览 / clickhouse / dashboard 仪表盘 / diagnostics 诊断 / resource 资源趋势)**，其余 system 模块(post/config/dict/notice/tenant 等部分已实现)
- monitor 已知缺口：① worker `metrics`/`list` 聚合可用，但本端 WorkerRegistry(login 切片) 未写 `qadmin:worker:{id}:snapshot:process` 进程快照，故 cpp 自身 worker 的 `hasMetrics=false`（其它写快照的后端正常）；`worker/trends` 端点已实现（`TrendSamplerService` 每 10s 采 eventLoopLag/rss/mysqlPool 近似点，环形 ≤180，每 30s 写 `snapshot:trends` 供跨 worker 聚合；workerId 空/self/all/指定 四态对齐 NestJS）；② job/jobLog/operlog/logininfor 的 export 导出已实现（XLSX，见下「Excel 导出」）；③ job 写操作未接 RepeatSubmit/OperationLog 装饰器（全后端 cpp 侧统一未实现）；④ cron `tenant_scope='1'` 按租户遍历未实现（demo 任务均为系统级 '0'，tick 一律忽略租户执行）
- monitor 批次4b 已知缺口：① **CPU 采样**：cpp 不在 PROFILEABLE_LANGS(仅 nestjs/go/rust)，本端 `runCpuProfile` 走结构化降级返回 `{lang:cpp,error:'cpp 暂不支持采样'}`(HTTP200)；诊断总线 `qadmin:diag:profile:cmd` 已订阅+应答(收到指向本端的指令写回不支持结构，发起方不空等)，dispatch 可经 `worker=` 采其他可采后端；diagnostics 的 realtime/report/diag-key 完整实现；② **ClickHouse `schema-diff`/`execute-ddl`**：已实现 — DDL 文件解析 + 库实际 schema 漂移比对（`ClickhouseDdl.h/.cc` 移植 NestJS splitSqlStatements/parseDdlForDatabase/parseColumnDef/normalize* 等，含 clone AS + ALTER ADD COLUMN 合并 + 物化视图 diff）；execute-ddl 逐语句执行 + clone 重写 + 末尾按 diff 自动补列 + warnings/errors 收集；getSchemaSnapshot 的 `ttlExpression` 已用 `extractTtlFromCreateQuery` 正则提取；CH 弱依赖不可用时 ClickHouseClient 抛 503 降级不阻塞；③ **server CPU 使用率**仅整机视角(读 /proc/stat)，未做容器 cgroup v2 配额视角(NestJS readCgroupCpu/Memory)；④ server `computerIp` 用 gethostname 主机名占位，未做出口网卡探测
- 资源趋势固定 cron(`resource.collectTableSizes` 每 6h / `resource.collectRedisMemory` 每 1h)在 main.cc 60s tick 线程内驱动，按 `qadmin:lock:cron:tracker:{name}:{minute}` SET NX PX120s 跨后端互斥；冷启动 List 空时 warm 采一条
- RBAC 周边端点已实现：user 的 profile/avatar/profile/updatePwd（个人中心）、user/role/post 的 export、user 的 importTemplate/importData（Excel 导入，见下「Excel 导入导出」）、岗位下拉（接入 `PostService.list`，user 的 getPostAndRole/one 的 posts 返回真实岗位列表）、分页偏好 pref/pagination（`UiPrefController`）
- RBAC 未做的租户/越权细化校验（NestJS 有）：角色建/改时「菜单属租户套餐子集」、用户改部门/角色/岗位时「目标资源同租户」逐项校验（本批仅做超管锚点保护 + 租户 WHERE 隔离 + del+insert 关联）
- menu treeselect 未做租户套餐菜单裁剪（pruneTree）；getCheckedKeys 已做父子联动叶子裁剪
- RBAC 写操作未做防重复提交(RepeatSubmit)与操作日志(Log)（NestJS 有对应装饰器，本后端 OperationLog/RepeatSubmit 守卫未实现）
- RedisUtil 用同步命令（登录热路径短可接受），高并发场景未改异步
- 邮件发送（`MailSender::send`）为占位实现：Drogon 无 SMTP 客户端、dev 镜像未装 SMTP 库，发测试邮件恒返回失败并落 `mail_log`（send_status=2）；账号/模板/日志 CRUD 完整可用。落地真实发送需引入 SMTP 库（libcurl SMTP / vmime）
- 字段加密 `CryptoUtil`（AES-256-GCM，格式对齐 NestJS crypto.ts）已提供但未对任何列实际启用：NestJS/C# 真值源同样未启用列加密（敏感列明文落库 + 出参打码 `******`，init.sql 种子为明文），共享同一 MySQL 时若单端写密文其它端无法解密，故 mail/sms/social 敏感列沿用「明文 + 打码」与全后端一致
- 批次5（tool/gen + infra/api_log + infra/file）已实现：
  - **tool/gen 代码生成器**：list/db-list/getInfo/importTable/update/remove/preview/genCode/synchDb/batchGenCode 全端点；模板产物面向 **C++/Drogon**（Service .h/.cc + Controller .h/.cc，照本后端 system 模块 raw SQL 形态）+ Vue3/ElementPlus + 菜单 SQL；STORE-method ZIP（`ZipWriter.h` 自实现 crc32，无 zlib 依赖）；genCode 沙箱限定 `codegen-output`（防路径逃逸）。**已知缺口**：生成的 C++ 产物不含 CMake 自动接入/路由注册说明（Drogon 编译期宏注册，拷贝后需自行加入 src 并重编）；tree 模板（tplCategory='tree'）按 crud 处理；子表（subTable*）未渲染
  - **infra/api_log**：拦截器经 `registerPreRoutingAdvice`(打开始时间戳) + `registerPostHandlingAdvice`(响应后落库) 融入既有 advice 链（与 CORS advice 并存，不重建中间件）；热路径 `execSqlAsync` fire-and-forget 不阻塞事件循环；脱敏 query/body 后写 request_params；`API_ACCESS_LOG_ENABLE=false` 整体跳过；清理 cron `infra.apiLogCleanup`（每天 02:00，分布式锁去重）按保留天数分批 LIMIT 1000 删除。**已知缺口**：错误日志按 HTTP>=500 判定（本后端控制器统一 catch 后以信封 HTTP200/body500 返回，advice 层无法区分业务 500 与框架未捕获异常，故仅框架级真 5xx 入 api_error_log，exceptionName 占位 'HttpError'、无堆栈）；postHandlingAdvice 仅对匹配到 handler 的请求触发（404 不记）；request_params 不含 path 参数（advice 层不可枚举路由占位符）
  - **infra/file**：上传(白名单 jpg/png/.../zip 拒 .html/.svg/.js + 20MB 上限)/下载(需登录防 IDOR)/list/删除 + 存储配置 CRUD/setMaster；密钥子键(accessKey/secretKey/password)出参打码 `******`、更新时打码值或留空保持原值(mergeConfigSecrets)；主配置 L1 进程缓存(配置变更清空)；通用上传 `/common/upload`+`/common/uploads`(本地落盘 /upload 前缀，不进 file 管理表)。**已知缺口**：仅 `local` 存储完整实现，`s3/ftp/sftp` 无对应 SDK 依赖(UnsupportedStorage 调用时抛 500)，与 NestJS s3/ftp/sftp 不对齐；mime 类型按扩展名白名单推导(MimeUtil，Drogon HttpFile::getContentType() 返回枚举无公开转字符串接口)；多 worker/多端共存时主配置 L1 仅清自己进程缓存(与 NestJS 同有此问题)
- 批次6b（proxy 高级：stress 压测 SSE + tls 指纹 + stats ClickHouse 统计）已实现：
  - **stats（ClickHouse 统计）**：`ProxyStatsChService` 复用既有 `ClickHouseClient`(8123 HTTP)，端点 `/proxy/stats/dashboard`(errorStats/latencyTrend/trafficDist/summary)、`/proxy/stats/switch-logs`({rows,total})、`/proxy/:id/latency-trend`、`/proxy/:id/context-history`，时间范围/分桶为固定映射(无注入面)、proxyId/contextKey/switchSource 走 `{name:Type}` 绑参。CH 弱依赖：不可用时 `ClickHouseClient` 抛 `ApiException(503)`，控制器透传降级不阻塞。**已知缺口**：写入段(insertRequestLogs/insertSwitchLogs)未实现——cpp 无代理转发热路径，不产生请求/切换日志；统计读取依赖其他承载流量的后端(nestjs/go/rust)写入 CH。`/proxy/:id/context-stats` 为运行态(Redis)非 CH，归 proxy CRUD 注册器(6a)
  - **tls 指纹**：`TlsFingerprintService` CRUD 落 `biz_tls_fingerprint_profile`(init.sql 内置 5 个种子，cpp 不再 seed)；写后广播 `INCR qadmin:tls_fp:version + PUBLISH qadmin:tls_fp:changed`(跨后端 reload 契约逐字一致)；内置配置不可删。`/proxy/tls-profiles/test` 用 **OpenSSL(已链 OpenSSL::SSL)真发 TLS 握手**——按 profile 设 cipher_list/groups/sigalgs/ALPN/min-max 版本，回报协商 protocol/cipher/authorized(verify 结果)。**已知缺口**：① 测试为**直连握手不经代理**(cpp 无代理出站客户端)；② `toTlsConnectOptions` 热路径缓存 + 版本轮询兜底未实现(cpp 无转发热路径，无需 L1 指纹缓存)，仅维护 Redis 版本广播供其他后端 reload；③ Go utls 专属列(cipherSuitesRaw/curvesRaw/extensions 等 uint16 数组)原样读写透传，cpp OpenSSL 握手不消费这些(仅 Go utls 用)
  - **stress 压测**：`ProxyStressService`(单例，类 DiagProfileBus) 完整实现**跨后端运行态契约**——`qadmin:proxy:stress:task:{taskId}` Hash{status,ticket,createdAt,proxyId,mode,error?} TTL10min、`active_count` String INCR/DECR 全局并发限制(MAX=2)、`stress:stop:{taskId}` Pub/Sub 停止信号(运行任务的 worker 按任务 `subscribe`，**不用 psubscribe**——该 API 未在本 Drogon 版本验证)、`stress:progress:{taskId}` Pub/Sub 进度广播。**SSE** 用 Drogon `newAsyncStreamResponse`(disableKickoffTimeout=true)：公开端点 + ticket 鉴权(EventSource 无法带 JWT)，任何 worker 可读 task 元数据并 serve(订阅 progress 频道)，初读终态直接补发并 close；subscriber 由进程级注册表持有，终态到达时 `queueInLoop` 延后销毁(避免在订阅回调内自毁 use-after-free)。listTasks(SCAN task:* 取 running)、stopTask(本 worker 直接 abort / 否则 PUBLISH stop, 幂等)、getPresetTargets(6 个预设逐字对齐)。**已知缺口(核心)**：cpp 为参考后端**不承载代理转发流量**，且 Drogon HttpClient 无代理(SOCKS/HTTP)出站支持，故「经代理向目标发压」的负载引擎(count/duration/step/bandwidth/explore/socks_diag 6 模式 + 延迟分位数/带宽/SOCKS 诊断)**未实现**；startTask 仍完整走运行态契约(占 active_count→建 Hash→起线程→终态广播→DECR)，worker 线程产出诚实 error 终态(说明无转发引擎)，SSE/stop/listTasks 对**其他后端发起的任务**完全可用
  - **proxy 质量检测** `/proxy/:id/quality-check`：结果 shape 对齐 NestJS checkProxyQuality（proxyId/score/grade/summary/exitIp/exitRegion/baseLatencyMs/checkedAt/items），但**诚实降级不伪造分数**——cpp 的 Drogon HttpClient 不支持上游代理隧道，无法经隧道发 HTTP 测可达性/取出口 IP（TCP 连通≠质量好），故校验代理存在后返回单条 `status="skip"` 信息项 + `grade="N/A"`（哨兵，非 A-F，表示未检测而非质量差）+ score=0 + exitIp/exitRegion 空。**已知缺口**：质量检测本体未实现，依赖承载转发的后端（nestjs/go/rust）
- **Excel 导入导出**（批次：ExcelService + 10 export 端点 + user 导入）：
  - `ExcelService`(`modules/common/ExcelService.{h,cc}`)：纯 C++ XLSX 写入器，基于既有 `ZipWriter`(STORE) 拼装 `[Content_Types].xml`/`_rels`/`workbook`/`worksheet`，单元格全 inlineStr。列配置由调用方显式传入（C++ 无装饰器反射），支持 dictType 字典翻译/readConverterExp 映射/separator 连接/suffix；`importTemplateXlsx` 出两行(propertyKey + 中文名[必填])。`ExcelHttp.h` 提供统一字典解析器(走 `DictService.getDictDataByDictType`)+ attachment 下载响应
  - **10 个 export 端点**：`system/{user,role,post,config,dict/type,dict/data}/export` + `monitor/{job,jobLog,operlog,logininfor}/export`，列定义逐字对齐各 NestJS 实体 `@Excel`（含 sys_yes_no/sys_normal_disable/sys_job_group/sys_job_status/sys_common_status/sys_oper_type 字典翻译、misfirePolicy readConverterExp），导出取全量(list take=0)，user/export 接数据权限 userAlias=user2
  - **user 导入**：`importTemplate`(下载模板) + `importData`(上传解析)。**严格只接受 multipart 字段名为 `file` 的上传**(对齐 NestJS FileInterceptor('file') / PHP `$request->file('file')`)，无该字段返 400 拒绝、不静默退回其它文件。文件类型白名单 `xlsx/xls/csv`(对齐 NestJS excelImportFilter)：`xlsx` 走 `XlsxReader::parse`(zlib raw inflate 解 DEFLATE + ZIP 中央目录 + sheet1.xml + sharedStrings.xml，inlineStr/sharedString 引用，按 `r="A1"` 列坐标落位防稀疏单元格错位)，`xls`(老式 OLE2/BIFF8 二进制)走 `XlsxReader::parseXls`(经 **libxls**，C++ 下 API 在 `namespace xls`、用 `using namespace xls`；xls_open_buffer 内存解析，charset=UTF-8，按 rows.lastrow/lastcol 遍历，**不按可见性过滤**(对齐 node-xlsx 读隐藏单元格内容)；文本取 cell.str，数字/RK 取 cell.d，公式 **str 指针非空即取 str（允许合法空字符串结果）**、仅在 str 指针为空时回退 numToStr(d) 防数值公式被读空)，`csv` 走 `XlsxReader::parseCsv`(RFC 4180：引号转义 `""`、字段内逗号/换行、去 UTF-8 BOM)。控制器层**校验首行表头与导入模板 propertyKey 完全一致**(对齐 NestJS excel.service data[0] 比对)——非模板列(如塞 deptId)一律拒绝，不会被写库。`UserService.insert`：先 `validAccountCount`(多租户开启且非系统租户(0)、account_count>0 时校验当前数+导入数≤上限) + 全量行校验(必填/查重/批内重名)+bcrypt 组装，再**单事务**内多行 INSERT(>1000 分片，整批原子，任一分片失败回滚全部)；导入不挂部门(dept_dept_id=NULL)，不写角色/岗位关联，对齐 NestJS insert。**依赖**：xlsx/csv 零外部依赖；**.xls 需 libxls**(github.com/libxls/libxls，BSD，dev 镜像 Dockerfile.dev 源码构建装 /usr/local，生产原生二进制构建机需先装 libxls，CMake `find_library NAMES xlsreader`)。**已知缺口**：导入列锁定 userName/nickName/phonenumber/password/status，不支持行内 deptId/roleIds/postIds(NestJS 支持 deptId 经 resolveDept 校验后落库——但 NestJS 导入因表头等值校验同样拒绝带 deptId 列的文件，故导入路径实际等价)

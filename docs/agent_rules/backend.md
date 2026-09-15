# qadmin 后端契约与项目锚点

涉及任一后端业务、共享存储、配置、时区、i18n 或协同契约时读取。本文件承接根 CLAUDE.md；已被后续明确决策推翻的历史描述只作背景，按决策说明保留仍有效的部分。

## 子项目与锚点

- server/：管理后台 API。NestJS 11 + TypeORM + MySQL + ioredis + Bull
- server_admin_ui/：管理后台前端。Vue 3 + Vite + Element Plus + Pinia
- server_go/：管理后台 API（Go 版，同构并全量对齐 NestJS）。Gin + GORM + MySQL + go-redis + viper
- server_rust/：管理后台 API（Rust 版，同构并全量对齐 NestJS）。Axum 0.8 + SeaORM + MySQL + fred + Tokio
- servers_ref/server_py/：管理后台 API（Python 版基座，与 NestJS 同构）。FastAPI + SQLAlchemy + MySQL + redis-py
- servers_ref/server_php/：管理后台 API（PHP 版，全量对齐 NestJS）。Webman(Workerman) + illuminate/database + illuminate/redis(predis)
- servers_ref/server_java/：管理后台 API（Java 版，全量对齐 NestJS）。Spring Boot + MyBatis-Plus + MySQL + Redis
- servers_ref/server_kotlin/：管理后台 API（Kotlin 版，部署上接管全部 cron）。Spring Boot + MyBatis-Plus + MySQL + Redis
- servers_ref/server_csharp/：管理后台 API（C# 版，对齐 NestJS）。.NET 10 + SqlSugar + MySQL + Redis
- 目录分层即优先级：主力 server/、同构基座 server_go/ server_rust/ 留在仓库根；其余降权参考实现（Python/PHP/Java/Kotlin/C#）统一收纳在 servers_ref/ 下。这 5 个后端按 cwd-相对引用共享数据目录时用 ../../server_data/...（比根级后端多一层 ../）
- 后端结构：src/modules/（框架功能：system/login/monitor/cache）、src/modules_biz/（业务模块，如 nav）、src/common/、src/shared/
- Go 基座结构：internal/base/（system/login/monitor 基座）、internal/app/（装配）、pkg/、config/、cmd/server（入口）
- Rust 基座结构：crates/{core,infra,middleware}（基础设施）、crates/{mod_system,mod_monitor}（功能模块）、crates/app（装配入口）
- PHP 结构：app/common/（契约+PHP8 attributes）、app/middleware/（反射读 attribute 的守卫链）、app/process/（worker 注册 + cron 调度常驻进程）、app/modules/（system/login/monitor + 额外模块）、app/biz/nav、config/
- 多套后端（NestJS/Go/Rust/Python/PHP）同构，共库部署。Go/Rust 与 server_php 一样全量对齐 NestJS（含 tenant/sms/mail/social/notify/i18n/sensitive_word/file/api_log/gen/nav）
- [人工决策-2026-06-19 14:02:41] Go/Rust 由「剥离业务的纯基座（只保 system/login/monitor）」改为全量对齐 NestJS 所有功能，推翻 [人工决策-2026-06-17 22:41:57] 中关于 Go/Rust 为纯基座的定位（该决策的目录分层部分仍有效）
- Redis key 文件：server/src/modules/sys_redis_keys.ts（NestJS）；servers_ref/server_php/app/common/RedisKeys.php（PHP）
- 时区配置：后端环境变量 BIZ_TIMEZONE（默认 Asia/Shanghai），前端环境变量 VITE_BIZ_TIMEZONE（默认 Asia/Shanghai）。各端读取位置——NestJS: server/src/common/env.ts env.bizTimezone + formatBizTime()；Go: server_go/config/config.go app.biz_timezone + pkg/utils/time.go BizLoc/FormatBizTime()/ParseBizTime()；Rust: server_rust/crates/core/src/config.rs app.biz_timezone + pretty_log.rs init_biz_timezone()；前端: server_admin_ui/src/shared/libs/env.js env.bizTimezone(←VITE_BIZ_TIMEZONE)、时间库 luxon 在 shared/libs/lib.js(utcToBiz 做 UTC→业务时区显示)。业务时区「日期范围」→ UTC 转换（纯日期查整天、datetime 精确、begin/end 各自可选、右闭、DST 安全）：NestJS server/src/common/env.ts bizDateRangeWhere()（返 TypeORM where 操作符），Go server_go/pkg/utils/time.go BizBeginToUtc()/BizEndExclusiveToUtc()，Rust server_rust/crates/core/src/time_utils.rs biz_begin_to_utc()/biz_end_exclusive_to_utc()。部署时前后端统一配置同一个 IANA 时区值
- 配置与时间库入口：业务配置单一入口 NestJS server/src/common/env.ts（process.env 只在此读，dotenv 引导在 main.ts、进程身份 SHARD_ID 用 NODE_APP_INSTANCE/pid 属例外）、前端 server_admin_ui/src/shared/libs/env.js（import.meta.env 只在此读）；时间库统一 luxon，server 从 src/common/libs.ts 导入 DateTime/luxonFrom、前端从 shared/libs/lib.js 导入 DateTime 与 formatDateTime/formatDateTimeShort/formatDate/formatUtc 助手，禁止直接 import luxon
- [人工决策-2026-06-14 04:46:46] server_php 共存与架构决策：运行时 Webman(Workerman) 常驻 worker；所有后端共享同一套 Redis key（admin:/sys:/captcha: 用于 session/缓存/在线，qadmin: 用于协同层 worker 注册+cron 锁）；定时任务全端从 Bull 改分布式锁调度(方案 A，锁 key qadmin:lock:cron:{jobId}:{unixMinute} NX PX90s，分钟粒度，NestJS 已去 Bull 用法)；代码生成器产出 Vue+PHP(Webman) 模板
- [人工决策-2026-06-28 19:17:54] Redis key 前缀统一为 qadmin: 全前缀，推翻 [人工决策-2026-06-14 04:46:46] 中"session/缓存/在线用裸 admin:/sys:/captcha:"的部分（该决策的 cron 锁/worker 注册/方案A/代码生成器部分仍有效）。原文字与 NestJS 真值源代码(sys_redis_keys.ts 早已全 qadmin: 前缀 + snake_case 段名，如 qadmin:admin:token/qadmin:admin:nick_name/qadmin:sys:config/qadmin:sys:dict/qadmin:captcha:{uuid})矛盾，导致 java/php/csharp(裸前缀阵营)与 NestJS/go/rust/kotlin(qadmin:阵营)共库时登录态互不可见。已统一 java/php/csharp 对齐 NestJS（含散落硬编码点：online strip/cache 监控分组 pattern/config·dict SCAN pattern；注意 clearCacheAll 须只清 qadmin:admin/captcha/sys 排除 workers/lock 运行态）
- 包管理分栈：后端 server/（及 llysc/pi 等同构后端）用 bun 装依赖（bun add/bun remove，不是 pnpm）；前端 server_admin_ui/ 用 pnpm。需安装/卸载的依赖照旧告诉用户、由用户自行执行
- 定时任务显式时区（通用规则「定时任务」的本项目落地）：NestJS @Cron({ timeZone })、Spring @Scheduled(zone)；多端同一 cron 抢锁细节见「多后端架构与协同契约」

## 多后端架构与协同契约

- NestJS(server/) 是唯一真值源：业务先在 NestJS 落地，再同构移植。改动先改 NestJS，Go/Rust 紧跟同构，其余后端为参考实现、不保证功能完整
- [人工决策-2026-06-17 22:41:57] 降权参考实现按目录分层：server_py/server_php/server_java/server_kotlin/server_csharp 移入 servers_ref/，仓库根只留 server(主力) + server_go/server_rust(同构基座) + server_admin_ui + server_data。下沉一层后这 5 个后端对 server_data 的 cwd-相对引用统一改为 ../../server_data/...；以 server_data/...(仓库根执行) 或 ${ROOT}/...(绝对根) 形态的引用不变
- 开发优先级：NestJS 主力 > Go/Rust 同构后端（全量对齐 NestJS，见 [人工决策-2026-06-19 14:02:41]）> Python/PHP/Java/Kotlin/C# 参考实现（已物理下沉到 servers_ref/，与目录分层对应）
- [人工决策-2026-06-19 16:18:05] 所有后端共享同一个 MySQL + Redis，可共享登录态，各后端唯一的区别是功能实现进度不同。表命名、Redis key 命名、模块结构对齐同源项目（D:\code\ssx\llysc、D:\code\pt\pt_mj\pi_node_manager）：系统表用 sys_ 前缀（sys_user/sys_role/sys_dept/sys_menu/sys_post/sys_config/sys_dict_type/sys_dict_data/sys_notice/sys_ui_pref），监控表用 mon_ 前缀（mon_oper_log/mon_logininfor）。当前 qadmin NestJS 的无前缀表名（user/role/dept）是早期遗留，待统一改为 sys_ 前缀对齐同源
- 协同层全后端统一（qadmin: 命名空间）：① Worker 注册到 qadmin:workers Hash（workerId 带语言标识 + 心跳，僵尸惰性清理），monitor 在线列表跨语言聚合；② Cron 每分钟 tick 抢 qadmin:lock:cron:{jobId}:{unixMinute}(SET NX PX90s)，抢到才执行、本端无该 handler 则跳过让给他端（详见 [人工决策-2026-06-14 04:46:46]）
- 协同层例外：C# 的 job 锁非分钟粒度（仅 C# 间互斥、不与他端互斥），慎同时部署多个 C#；Kotlin 部署上专职接管全部 cron
- 跨后端契约必须各后端逐字一致：redis key 命名、qadmin:workers/cron 锁结构、i18n 错误码 + catalog（见下）。改契约同步所有后端；key 文件指针见上「Redis key 文件」

## i18n 与错误码契约 [人工决策-2026-06-14 18:09:40]

- 路线：不引 nestjs-i18n，扩展自研 i18n（server/src/common/i18n/，决策理由见 error_code.ts 顶部注释）
- 错误响应信封 { code, msg, errCode? }：code 粗粒度状态码（前端判成功/重登的开关，200/401/500，语义不可改）；msg 按请求语言渲染；errCode 新增的语言无关语义码（客户端 key off 它做自定义文案/分支），仅 bizError() 抛出的异常带
- 错误码统一注册：业务异常一律 bizError('CODE')（注册表 error_code.ts），禁止 throw new ApiException('硬编码中文')；新错误码加一行注册 + 在 locales.ts 各语言包补同名 catalog key
- 校验失败：全局 ValidationPipe 的 exceptionFactory 按 class-validator 约束名自动翻译（validation.* catalog，DTO 无需逐个加 message）；DTO 显式填 catalog key 可精细覆盖
- 语言开关（env）：默认按 Accept-Language 协商；I18N_ENABLED=false 或设 I18N_FORCE_LANG 锁定单语言（只服务中国大陆设 false 即全程中文）；兜底语言 I18N_DEFAULT_LANG（默认 zh-CN）
- errCode + catalog 是跨后端契约：语义码与 key 命名各后端逐字一致，任一后端服务同一请求翻出的文案一致；前端 @/libs/error_code 可扩展为 errCode→文案映射做客户端翻译

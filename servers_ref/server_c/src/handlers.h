// 登录垂直切片 handler 声明 + JWT 守卫
#ifndef QADMIN_HANDLERS_H
#define QADMIN_HANDLERS_H

#include <microhttpd.h>
#include <stdbool.h>
#include "common/http.h"

enum MHD_Result register_frontend_routes(struct MHD_Connection *conn,http_ctx_t *ctx,bool *matched);
void frontend_monitor_start(void);

// ===== RBAC 模块路由注册（router.c 统一接入）=====
// 匹配本模块路径则置 *matched=true 并返回响应；否则 *matched=false 让 router 继续分发
// 内部自跑 auth_guard(JWT 守卫) + authz_require(权限串) + 按需 authz_data_scope
enum MHD_Result register_dept_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
enum MHD_Result register_menu_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
enum MHD_Result register_role_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
enum MHD_Result register_user_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
enum MHD_Result register_post_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
enum MHD_Result register_notice_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// 租户/套餐为平台级资源（@TenantIgnore）：内部跑 auth_guard（公开端点除外）+ 平台超管守卫 + 权限串。
// /system/tenant 与 /system/tenant-package 路径互斥，注册顺序不影响正确性
enum MHD_Result register_tenant_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
enum MHD_Result register_tenant_package_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// i18n 公开端点（无 JWT 守卫）；ui_pref 仅需登录（内部自跑 auth_guard）
// ui_pref 与 user 共用 /system/user 前缀，主 router 必须先调 ui_pref 再调 user
enum MHD_Result register_i18n_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
enum MHD_Result register_ui_pref_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// 参数配置 / 字典：内部跑 auth_guard + 权限串守卫；写操作后 del 缓存 + INCR version + PUBLISH refresh
enum MHD_Result register_config_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
enum MHD_Result register_dict_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// 敏感词：CRUD 判权限串，test 仅需登录（内部跑 auth_guard）；进程内 DFA trie，写后重建
enum MHD_Result register_sensitive_word_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// 邮件 / 短信：内部跑 auth_guard + 权限串守卫；账号/渠道 CRUD + 模板 CRUD + 日志查询 + 发测试
enum MHD_Result register_mail_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
enum MHD_Result register_sms_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// 站内信 notify：模板 CRUD + 发送测试需权限串守卫；我的消息端点仅需登录（按 auth_user_id 归属）
// 社交 social：authorize-url/login 公开（无 JWT），bind/unbind/my-binds 需登录，client/* 权限串守卫
enum MHD_Result register_notify_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
enum MHD_Result register_social_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);

// monitor 在线用户：列表 SCAN qadmin:admin:online:* + 单条强退（内部跑 auth_guard + online:query/forceLogout 权限串）
enum MHD_Result register_online_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// monitor worker：在线 worker 列表 + 指标快照聚合（内部跑 auth_guard + resource:list 权限串）
enum MHD_Result register_worker_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);

// monitor 审计日志：操作日志 / 登录日志 list 分页 + clean 清空 + delete 按 id（内部跑 auth_guard + 权限串守卫）
// export 未实现（server_c 无 excel 能力）
enum MHD_Result register_operlog_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
enum MHD_Result register_logininfor_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);

// monitor 定时任务：job CRUD + 执行一次 + 改状态 + jobLog 查询/清空/删除（内部跑 auth_guard + monitor:job:* 权限串）
// cron 60s tick 调度线程独立运行（cron.c），抢 qadmin:lock:cron:{jobId}:{bucket} 锁跨后端恰好执行一次
// export 未实现（server_c 无 excel 能力）
enum MHD_Result register_job_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);

// monitor 数据库浏览：INFORMATION_SCHEMA 只读自省（tables/columns/indexes/data/create-sql）
// 全库读（含凭据表）→ 锁 admin 角色（内部跑 auth_guard + role_keys 含 'admin' 或 god-mode '*:*:*'）
enum MHD_Result register_database_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// monitor ClickHouse：弱依赖；server_c 无对外 HTTP 客户端 + 无 CH 配置，所有端点过守卫后回 503 降级（见 knownGaps）
enum MHD_Result register_clickhouse_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);

// 批次4b monitor 其余只读监控
// server 资源：GET /monitor/server（cpu/mem/sys/sysFiles/node，读 /proc 与 cgroup v2）（内部跑 auth_guard + monitor:server:query）
enum MHD_Result register_server_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// dashboard 聚合：GET /monitor/dashboard（server/mysql/redis/clickhouse/process/cluster 单接口聚合，逐子系统容错）
// clickhouse 卡片恒 connected:false（server_c 无 CH 客户端）（内部跑 auth_guard + monitor:dashboard:query）
enum MHD_Result register_dashboard_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// resource 资源趋势：表大小快照 + Redis 内存采样查询（内部跑 auth_guard + monitor:resource:list）
enum MHD_Result register_resource_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// resource 固定 cron 驱动线程（detached）：表大小 6h / Redis 内存 1h 采集，抢 tracker 锁跨后端互斥
// 进程启动时调用一次（main.c）。诊断 CPU 采样总线不在本批（PROFILEABLE_LANGS 不含 c）
void resource_cron_start(void);

// monitor 缓存监控：redis 概览 + 分类白名单 + getKeys/getValue + clearCacheName/Key/All（内部跑 auth_guard + monitor:cache:* 权限串）
// cacheList 白名单逐字对齐 NestJS，故意排除运行态协同 key（workers/worker/lock/admin:repeat）
enum MHD_Result register_cache_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// monitor 性能诊断：管理端 cpu-profile(dispatch)/workers/realtime/report/diag-key + 公开端 /monitor/diag/*（X-Diag-Key）
// C 不支持真实 CPU 采样（lang=c 不在 PROFILEABLE_LANGS），仅参与采样指令总线并回写「暂不支持采样」
enum MHD_Result register_diag_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// CPU 采样指令总线订阅（pthread + 独立阻塞订阅连接）。进程启动时调用一次（main.c）
void diag_bus_start(void);

// tool 代码生成器（tool/gen）：表导入/列配置/预览/同步 + ZIP 下载（自包含 zip_writer）
// 内部跑 auth_guard + tool:gen:* 权限串守卫。gen 为平台级工具，无租户隔离
// 产物：C 后端骨架(db_<biz>.c/.h + <biz>.c) + Vue3 前端 + 菜单 SQL（树表/子表/导入导出记 knownGap）
enum MHD_Result register_gen_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);

// infra/api-log（访问/错误日志）：采集（main.c 在分发后调用 api_log_capture）+ 查询端点 + 清理 cron
//   采集融入既有请求生命周期不重建中间件，热路径 fire-and-forget；开关 API_ACCESS_LOG_ENABLE
//   端点内部跑 auth_guard + infra:api-access-log:* / infra:api-error-log:* 权限串
enum MHD_Result register_api_log_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// 访问日志采集：读 http_obs_*（线程局部观测的 HTTP 状态/信封 code/msg）落库。start_ms 为请求开始单调时钟毫秒
void api_log_capture(struct MHD_Connection *conn, http_ctx_t *ctx, double start_ms);
// API 日志清理固定 cron（detached 线程，每天 02:00 业务时区，抢 tracker 锁跨后端互斥）。进程启动时调用一次
void api_log_cron_start(void);

// infra/file（文件管理）：上传/下载/列表/删除 + 存储配置 CRUD
//   上传扩展名白名单（拒 .html/.svg/.js）+ 20MB 限 + 按 yyyy/MM/dd/UUID 生成 key；密钥子键出参打码/更新保原值
//   存储后端 server_c 仅实现 local（本地落盘），s3/ftp/sftp 见 knownGaps。内部跑 auth_guard + infra:file:* / infra:file-config:*
enum MHD_Result register_file_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);

// 通用上传：POST /common/upload（单文件）+ /common/uploads（多文件，≤20）。
//   落盘 env.upload_path，返回 /upload 前缀路径；仅需登录（内部跑 auth_guard，无权限串，对齐 NestJS UploadController）
enum MHD_Result register_common_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);

// 批次6a biz 业务模块：导航 nav + 随言 isay（biz_nav_*/biz_isay 全局表，无租户隔离）
// nav：/nav/data 公开，写操作判 biz:nav:add/edit/remove；读端点仅需登录
//   check-url 无对外 HTTP 客户端，仅 SSRF 黑名单 + URL 校验（见 knownGaps）
// isay：/isay/public 公开（仅 status='0'），其余 biz:isay:query/add/edit/remove
enum MHD_Result register_nav_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
enum MHD_Result register_isay_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);

// biz/proxy_pool 健康检查（base=/proxy，与 proxy CRUD 共用前缀）：仅认领健康相关子路径，
//   POST /proxy/health-check/all · GET|PUT /proxy/config/health-check · POST /proxy/:id/health-check
//   · POST /proxy/:id/quality-check · GET|DELETE /proxy/:id/health-history
//   非健康子路径返回 *matched=false 让 proxy CRUD 注册器接手（router 必须先调本注册器再调 proxy CRUD）。
//   leader 锁 qadmin:proxy:health_check_lock 跨后端互斥；history List≤50 条 7 天 TTL。
//   实际探测：server_c 无对外 HTTP 客户端 → 占位结果（healthy=false，见 knownGaps）。
//   内部跑 auth_guard + biz:proxy:* 权限串守卫
enum MHD_Result register_proxy_health_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// 代理健康检查定时线程（detached，每 2 分钟 tick，cronEnabled 门控 + 抢 leader 锁跨后端互斥）
// 进程启动时调用一次（main.c）
void proxy_health_cron_start(void);

// biz/proxy_pool 代理/分组 CRUD + 路由表配置 + init（base=/proxy）：读端点仅需登录，
//   写端点判 biz:proxy:add/edit/remove；写路径落库后全量重建 Redis 路由态
//   （HSET qadmin:proxy:configs/groups + group:members + INCR route:version + PUBLISH config-changed）
//   分组写操作抢 qadmin:proxy:group_write_lock(PX10s, compare-and-del 释放)
//   router 必须先调 register_proxy_health_routes（认领健康子路径），未命中再调本注册器
//   未实现：TLS 指纹/压测/CH 统计（过守卫后 503 降级，见 knownGaps）
enum MHD_Result register_proxy_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);

// 批次6b biz/proxy_pool TLS 指纹配置（base=/proxy，仅认领 /proxy/tls-profiles*）：
//   list/详情仅需登录；create/update/delete/test 判 biz:proxy:add/edit/remove
//   写后 INCR qadmin:tls_fp:version + PUBLISH qadmin:tls_fp:changed（跨后端 reload 契约）
//   /test 实际探测未实现（server_c 无对外 TLS 客户端 → 占位结果，见 knownGaps）
//   router 必须先于 register_proxy_routes 调用（proxy CRUD 对 /tls-profiles 有 503 兜底）
enum MHD_Result register_proxy_tls_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// 批次6b biz/proxy_pool ClickHouse 统计（base=/proxy，认领 /proxy/stats/* + /proxy/:id/(latency-trend|
//   context-history|context-stats)）：仅需登录；CH 弱依赖，server_c 无 CH 客户端 → 全部 503 降级（见 knownGaps）
//   router 必须先于 register_proxy_routes 调用
enum MHD_Result register_proxy_stats_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// 批次6b biz/proxy_pool 压测（base=/proxy，仅认领 /proxy/stress-test*）：
//   POST /proxy/stress-test 启动 + POST /stop/:id 停止 判 biz:proxy:edit；GET /tasks /targets 仅登录；
//   GET /stream/:taskId?ticket= 为公开 SSE（无 JWT，ticket 认证），流式输出 progress Pub/Sub 快照
//   任务全局状态在 Redis（task Hash + active_count INCR/DECR MAX2 + progress/stop Pub/Sub）
//   实际打流量未实现（server_c 无对外 HTTP 客户端 → 占位错误终态，见 knownGaps）
//   router 必须先于 register_proxy_routes 调用（proxy CRUD 对 /stress-test 有 503 兜底）
enum MHD_Result register_proxy_stress_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched);
// 压测跨 worker 停止信号订阅线程（pthread + 独立阻塞订阅连接，psubscribe stress:stop:*）
// 进程启动时调用一次（main.c）
void proxy_stress_start(void);

// 各端点处理函数（router 按 method+path 分发）
enum MHD_Result handle_login(struct MHD_Connection *conn, http_ctx_t *ctx);
enum MHD_Result handle_logout(struct MHD_Connection *conn, http_ctx_t *ctx);
enum MHD_Result handle_captcha_image(struct MHD_Connection *conn, http_ctx_t *ctx);
enum MHD_Result handle_check_captcha_required(struct MHD_Connection *conn, http_ctx_t *ctx);
enum MHD_Result handle_get_info(struct MHD_Connection *conn, http_ctx_t *ctx);
enum MHD_Result handle_get_routers(struct MHD_Connection *conn, http_ctx_t *ctx);

// ===== JWT 守卫（鉴权端点用）=====
// 从 ctx->authorization 取 Bearer token，跑校验链：
//   验签+过期 → Redis 取 token(单键==或Set成员) → 比对 pv → DB 用户状态/租户回绑
// 成功填充 ctx->auth_user_id / auth_tenant_id 返回 NULL；失败返回 errCode 串（如 "SESSION_EXPIRED"）
const char *auth_guard(http_ctx_t *ctx);

// 登录失败计数判定：该 IP 失败次数 >= 3 需验证码
int auth_login_attempts(const char *ip);
void auth_increment_login_attempts(const char *ip);
void auth_reset_login_attempts(const char *ip);
// 验证码校验：取出即删，大小写不敏感。正确返回 true
int auth_check_captcha(const char *uuid, const char *code);

#endif

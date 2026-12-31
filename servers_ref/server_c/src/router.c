// 路由分发：method + path → handler。公开端点直连；鉴权端点先跑 JWT 守卫
#include "router.h"
#include "handlers.h"

#include <stdio.h>
#include <string.h>

// 匹配 method + path
static int match(http_ctx_t *ctx, const char *method, const char *path) {
  return strcmp(ctx->method, method) == 0 && strcmp(ctx->path, path) == 0;
}

enum MHD_Result router_dispatch(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;

  bool frontend_matched=false;
  enum MHD_Result frontend_result=register_frontend_routes(conn,ctx,&frontend_matched);
  if(frontend_matched)return frontend_result;

  // ===== 公开端点 =====
  if (match(ctx, "POST", "/login")) return handle_login(conn, ctx);
  if (match(ctx, "POST", "/logout")) return handle_logout(conn, ctx);
  if (match(ctx, "GET", "/captchaImage")) return handle_captcha_image(conn, ctx);
  if (match(ctx, "GET", "/check-captcha-required")) return handle_check_captcha_required(conn, ctx);

  // ===== 鉴权端点：先跑 JWT 守卫 =====
  if (match(ctx, "GET", "/getInfo") || match(ctx, "GET", "/getRouters") || match(ctx, "POST", "/session/heartbeat")) {
    const char *err = auth_guard(ctx);
    if (err) return http_send_biz_error(conn, lang, err);
    if (strcmp(ctx->path, "/session/heartbeat") == 0) {
      char data[128];
      snprintf(data, sizeof(data), "{\"idleExpireAt\":%ld000,\"maxExpireAt\":%ld000}", ctx->idle_expire_at, ctx->max_expire_at);
      return http_send_ok(conn, lang, data);
    }
    if (strcmp(ctx->path, "/getInfo") == 0) return handle_get_info(conn, ctx);
    return handle_get_routers(conn, ctx);
  }

  // ===== RBAC 模块（各模块内部自跑 auth_guard + authz_require）=====
  // 命中本模块路径则置 matched=true 并返回响应；否则继续后续分发
  bool matched = false;
  enum MHD_Result ret;
  // ui_pref 须先于 user：/system/user/pref/pagination 会被 user 的 :userId 通配吞掉
  ret = register_ui_pref_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_user_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_role_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_menu_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_dept_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_post_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_notice_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_config_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_dict_routes(conn, ctx, &matched);
  if (matched) return ret;
  // tenant-package 须先于 tenant，避免前缀吞并（tenant 匹配已排除 -package，仍按注释顺序接入）
  ret = register_tenant_package_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_tenant_routes(conn, ctx, &matched);
  if (matched) return ret;
  // i18n 三端点公开，内部不跑 JWT 守卫
  ret = register_i18n_routes(conn, ctx, &matched);
  if (matched) return ret;
  // 批次3 通知类模块
  ret = register_mail_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_sms_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_notify_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_social_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_sensitive_word_routes(conn, ctx, &matched);
  if (matched) return ret;
  // 批次4a monitor 审计日志
  ret = register_operlog_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_logininfor_routes(conn, ctx, &matched);
  if (matched) return ret;
  // 批次4a monitor 在线用户 + worker 聚合
  ret = register_online_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_worker_routes(conn, ctx, &matched);
  if (matched) return ret;
  // 批次4a monitor 定时任务（jobLog 不是 job 子路径，前缀不冲突，注册顺序不影响）
  ret = register_job_routes(conn, ctx, &matched);
  if (matched) return ret;
  // 批次4b monitor 数据库浏览（admin 角色）+ ClickHouse（弱依赖 503 降级）
  ret = register_database_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_clickhouse_routes(conn, ctx, &matched);
  if (matched) return ret;
  // 批次4b monitor server 资源 / dashboard 聚合 / resource 资源趋势
  ret = register_server_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_dashboard_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_resource_routes(conn, ctx, &matched);
  if (matched) return ret;
  // 批次4b monitor 缓存监控 + 性能诊断（diag 同时接 /monitor/diag/* 公开端与 /monitor/diagnostics 管理端）
  ret = register_cache_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_diag_routes(conn, ctx, &matched);
  if (matched) return ret;

  // 批次5 tool 代码生成器（/tool/gen，平台级工具，无租户隔离）
  ret = register_gen_routes(conn, ctx, &matched);
  if (matched) return ret;

  // 批次5 infra 基础设施：API 日志查询 + 文件管理（平台级，无租户隔离）
  ret = register_api_log_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_file_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_common_routes(conn, ctx, &matched);
  if (matched) return ret;

  // 批次6a biz 业务模块：导航 nav + 随言 isay（/nav、/isay；biz_* 全局表，无租户隔离）
  // 含公开端点：/nav/data、/isay/public（模块内部对公开端点不跑 JWT 守卫）
  ret = register_nav_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_isay_routes(conn, ctx, &matched);
  if (matched) return ret;

  // 批次6a biz/proxy_pool 健康检查（/proxy，与 proxy CRUD 共用前缀）
  // 必须先于 proxy CRUD 注册器：本注册器只认领健康子路径，其余 matched=false 交给 proxy CRUD
  ret = register_proxy_health_routes(conn, ctx, &matched);
  if (matched) return ret;
  // 批次6b biz/proxy_pool TLS 指纹（/proxy/tls-profiles*）+ CH 统计（/proxy/stats/* + per-proxy CH 子路径）
  // 必须先于 proxy CRUD 注册器：proxy CRUD 对这些子路径有 503 兜底，先认领才能落到真实 TLS CRUD / CH 降级
  ret = register_proxy_tls_routes(conn, ctx, &matched);
  if (matched) return ret;
  ret = register_proxy_stats_routes(conn, ctx, &matched);
  if (matched) return ret;
  // 批次6b biz/proxy_pool 压测（/proxy/stress-test*）：SSE 流式 + 任务编排
  // 必须先于 proxy CRUD 注册器：proxy CRUD 对 /stress-test 有 503 兜底
  ret = register_proxy_stress_routes(conn, ctx, &matched);
  if (matched) return ret;
  // biz/proxy_pool 代理/分组 CRUD + 路由表配置 + init（健康/TLS/统计子路径已被上面认领）
  ret = register_proxy_routes(conn, ctx, &matched);
  if (matched) return ret;

  // 未匹配
  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

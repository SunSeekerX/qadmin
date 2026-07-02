// monitor 登录日志 mon_logininfor 查询管理端点。逐字对齐 NestJS mon_log.controller.ts（logininfor/*）
// 所有端点鉴权：本文件内先跑 auth_guard 注入 ctx->auth_user_id，再 authz_require 判权限串
// 路由经 register_logininfor_routes 统一接入 router.c（签名对齐 register_notice_routes）
// 导出 export 未实现（server_c 无 excel 能力，见 knownGaps）
#include "handlers.h"
#include "common/authz.h"
#include "modules/monitor/db_monlog.h"
#include "common/http.h"
#include "common/time_util.h"
#include "common/env.h"

#include <microhttpd.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// 取查询参数（缺失返回 NULL）
static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// 解析逗号分隔 id 串到 out（最多 max），返回数量
static int parse_id_list(const char *s, long *out, int max) {
  int n = 0;
  if (!s) return 0;
  const char *p = s;
  while (*p && n < max) {
    char *end;
    long v = strtol(p, &end, 10);
    if (end == p) break;
    out[n++] = v;
    p = end;
    while (*p == ',') p++;
  }
  return n;
}

// GET /monitor/logininfor/list 分页查询
static enum MHD_Result do_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:logininfor:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  // 业务时区日期范围串 → UTC（DB 存 UTC，禁止业务时区裸串直接比较），转换失败/空则不加该条件
  const char *begin_in = q(conn, "params[beginTime]");
  const char *end_in = q(conn, "params[endTime]");
  char lo[20], hi[20];
  const char *begin_use = (begin_in && biz_begin_to_utc(begin_in, g_env.biz_timezone, lo, sizeof(lo))) ? lo : NULL;
  const char *end_use = (end_in && biz_end_inclusive_to_utc(end_in, g_env.biz_timezone, hi, sizeof(hi))) ? hi : NULL;
  char *data = db_logininfor_list_json(
    q(conn, "ipaddr"), q(conn, "userName"), q(conn, "status"),
    begin_use, end_use,
    q(conn, "orderByColumn"), q(conn, "isAsc"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// DELETE /monitor/logininfor/clean 清空
static enum MHD_Result do_clean(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:logininfor:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  db_result_t r = db_logininfor_clean();
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// DELETE /monitor/logininfor/:logininforIds 删除（逗号分隔）
static enum MHD_Result do_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:logininfor:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  long info_ids[1024];
  int count = parse_id_list(ids_str, info_ids, 1024);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_logininfor_delete(info_ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// ========== 路由分发（主控在 router.c 调用）==========
// 匹配本模块路径则跑 auth_guard + 对应 handler，置 *matched=true 并返回响应；
// 未匹配则 *matched=false（router 继续后续分发）。path 已剥离 api_global_prefix。
enum MHD_Result register_logininfor_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/monitor/logininfor";
  size_t blen = strlen(base);
  int is_logininfor = strcmp(p, base) == 0 || strncmp(p, "/monitor/logininfor/", 20) == 0;
  if (!is_logininfor) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 所有 logininfor 端点均需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;  // "" | "/list" | "/clean" | "/export" | "/1,2,3"

  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return do_list(conn, ctx);
  if (strcmp(m, "DELETE") == 0 && strcmp(rest, "/clean") == 0) return do_clean(conn, ctx);

  // 参数化路径 /monitor/logininfor/{ids}（rest 形如 "/123" 或 "/1,2,3"）
  if (strcmp(m, "DELETE") == 0 && rest[0] == '/' && rest[1] != '\0' && !strchr(rest + 1, '/')) {
    return do_delete(conn, ctx, rest + 1);
  }

  // 路径属本模块但 method/子路径不匹配（含未实现的 POST /export）
  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

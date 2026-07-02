// sys_notice 通知公告管理端点（CRUD）。逐字对齐 NestJS sys_notice.controller.ts
// 所有端点鉴权：本文件内先跑 auth_guard 注入 ctx->auth_user_id，再 authz_require 判权限串
// 路由经 register_notice_routes 统一接入 router.c（签名对齐 register_dept_routes）
#include "handlers.h"
#include "common/authz.h"
#include "modules/system/db_notice.h"
#include "modules/monitor/db_monlog.h"
#include "common/env.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// 取查询参数（缺失返回 NULL）
static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// 有效租户号：tenant_enable 时用 JWT 回绑的 auth_tenant_id，否则 -1（不过滤）
static long eff_tenant(http_ctx_t *ctx) {
  return g_env.tenant_enable ? ctx->auth_tenant_id : -1;
}

// 取 body 字符串字段（缺失返回 def）
static const char *json_str(cJSON *body, const char *key, const char *def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : def;
}

// 取 body 数字字段（缺失返回 def；字符串数字也接受）
static long json_num(cJSON *body, const char *key, long def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  if (cJSON_IsNumber(it)) return (long)it->valuedouble;
  if (cJSON_IsString(it) && it->valuestring[0]) return atol(it->valuestring);
  return def;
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

// ========== 各端点 ==========

// 新增/编辑公共体（add: noticeId 无；update: 有 noticeId）
static enum MHD_Result do_add_or_update(struct MHD_Connection *conn, http_ctx_t *ctx, bool is_update) {
  const char *lang = ctx->accept_language;
  const char *perm = is_update ? "system:notice:edit" : "system:notice:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long notice_id = is_update ? json_num(body, "noticeId", 0) : 0;
  if (is_update && notice_id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  const char *notice_type = json_str(body, "noticeType", "");
  if (!notice_type[0]) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  // noticeTitle 最大长度 50（对齐 NestJS DTO @MaxLength(50) / varchar(50)）
  if (strlen(json_str(body, "noticeTitle", "")) > 50) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_notice_add_or_update(
    notice_id, json_str(body, "noticeTitle", ""), notice_type,
    json_str(body, "noticeContent", ""), json_str(body, "status", "0"),
    json_str(body, "remark", ""), user_name, eff_tenant(ctx));
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  db_oper_log_insert("通知公告", is_update ? "3" : "2", "NoticeController.addOrUpdate()",
                     ctx->method, user_name, "", ctx->path, ctx->client_ip, ctx->body, 0, NULL);
  return http_send_ok(conn, lang, NULL);
}

// GET /system/notice/list 分页查询
static enum MHD_Result do_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:notice:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_notice_list_json(q(conn, "noticeTitle"), q(conn, "createBy"), q(conn, "noticeType"),
                                   eff_tenant(ctx), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /system/notice/:noticeId 单查
static enum MHD_Result do_one(struct MHD_Connection *conn, http_ctx_t *ctx, long notice_id) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:notice:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char *data = db_notice_one_json(notice_id, eff_tenant(ctx));
  enum MHD_Result ret = http_send_ok(conn, lang, data);  // null → data:null
  free(data);
  return ret;
}

// DELETE /system/notice/:noticeIds 删除（逗号分隔）
static enum MHD_Result do_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:notice:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  long notice_ids[256];
  int count = parse_id_list(ids_str, notice_ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_notice_delete(notice_ids, count, eff_tenant(ctx));
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_oper_log_insert("通知公告", "4", "NoticeController.delete()",
                     ctx->method, user_name, "", ctx->path, ctx->client_ip, NULL, 0, NULL);
  return http_send_ok(conn, lang, NULL);
}

// ========== 路由分发（主控在 router.c 调用）==========
// 匹配本模块路径则跑 auth_guard + 对应 handler，置 *matched=true 并返回响应；
// 未匹配则 *matched=false（router 继续后续分发）。path 已剥离 api_global_prefix。
enum MHD_Result register_notice_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/system/notice";
  size_t blen = strlen(base);
  int is_notice = strcmp(p, base) == 0 || strncmp(p, "/system/notice/", 15) == 0;
  if (!is_notice) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 所有 notice 端点均需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;  // "" | "/list" | "/123"

  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return do_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && rest[0] == '\0') return do_add_or_update(conn, ctx, false);
  if (strcmp(m, "PUT") == 0 && rest[0] == '\0') return do_add_or_update(conn, ctx, true);

  // 参数化路径 /system/notice/{id}（rest 形如 "/123" 或 "/1,2,3"）
  if (rest[0] == '/' && rest[1] != '\0' && !strchr(rest + 1, '/')) {
    const char *id_str = rest + 1;
    if (strcmp(m, "GET") == 0) return do_one(conn, ctx, atol(id_str));
    if (strcmp(m, "DELETE") == 0) return do_delete(conn, ctx, id_str);
  }

  // 路径属本模块但 method/子路径不匹配
  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

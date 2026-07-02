// 站内信 notify 管理端点（模板 CRUD + 发送测试 + 我的消息）。逐字对齐 NestJS sys_notify.controller.ts
// 所有端点先跑 auth_guard 注入 ctx->auth_user_id；模板/发送端点再 authz_require 判权限串；
// 我的消息端点仅需登录（按 ctx->auth_user_id 归属，无权限串）
// 路由经 register_notify_routes 统一接入 router.c（签名对齐 register_notice_routes）
#include "handlers.h"
#include "common/authz.h"
#include "modules/system/db_notify.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// 取查询参数（缺失返回 NULL）
static const char *qp(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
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

// body 中 key 必须是字符串（对齐 @IsString 必填）
static bool req_str(cJSON *body, const char *key) {
  return cJSON_IsString(cJSON_GetObjectItem(body, key));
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

// 取 body 中 ids 数组（数字/字符串元素都接受）到 out，返回数量
static int json_id_array(cJSON *body, const char *key, long *out, int max) {
  cJSON *arr = cJSON_GetObjectItem(body, key);
  if (!cJSON_IsArray(arr)) return 0;
  int n = 0;
  cJSON *it = NULL;
  cJSON_ArrayForEach(it, arr) {
    if (n >= max) break;
    if (cJSON_IsNumber(it)) out[n++] = (long)it->valuedouble;
    else if (cJSON_IsString(it) && it->valuestring[0]) out[n++] = atol(it->valuestring);
  }
  return n;
}

// ========== 模板端点 ==========

// 新增/编辑模板共用体（add: 无 id；update: 有 id）
static enum MHD_Result do_template_save(struct MHD_Connection *conn, http_ctx_t *ctx, bool is_update) {
  const char *lang = ctx->accept_language;
  const char *perm = is_update ? "system:notify-template:edit" : "system:notify-template:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long id = is_update ? json_num(body, "id", 0) : 0;
  if (is_update && id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  // ReqAddSysNotifyTemplate: name/code/content @IsString(必填)
  if (!req_str(body, "name") || !req_str(body, "code") || !req_str(body, "content")) {
    cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r;
  if (is_update) {
    r = db_notify_template_update(id, json_str(body, "name", ""), json_str(body, "code", ""),
                                  json_str(body, "nickname", ""), json_str(body, "content", ""),
                                  json_str(body, "type", "system"), json_str(body, "status", "0"), user_name);
  } else {
    r = db_notify_template_add(json_str(body, "name", ""), json_str(body, "code", ""),
                               json_str(body, "nickname", ""), json_str(body, "content", ""),
                               json_str(body, "type", "system"), json_str(body, "status", "0"), user_name);
  }
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result do_template_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:notify-template:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  int page_num = qp(conn, "pageNum") ? atoi(qp(conn, "pageNum")) : 1;
  int page_size = qp(conn, "pageSize") ? atoi(qp(conn, "pageSize")) : 10;
  char *data = db_notify_template_list_json(qp(conn, "name"), qp(conn, "code"), qp(conn, "status"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result do_template_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:notify-template:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char *data = db_notify_template_one_json(id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result do_template_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:notify-template:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  long ids[256];
  int count = parse_id_list(ids_str, ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_notify_template_delete(ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// POST /system/notify/send-test 按模板发站内信
static enum MHD_Result do_send_test(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:notify-template:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *code = json_str(body, "templateCode", "");
  long user_id = json_num(body, "userId", 0);
  cJSON *params = cJSON_GetObjectItem(body, "params");
  char *params_json = (params && !cJSON_IsNull(params)) ? cJSON_PrintUnformatted(params) : NULL;

  db_result_t r = db_notify_send(code, user_id, params_json);
  if (params_json) free(params_json);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// ========== 我的消息端点（仅需登录，按 ctx->auth_user_id 归属）==========

static enum MHD_Result do_my_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  int page_num = qp(conn, "pageNum") ? atoi(qp(conn, "pageNum")) : 1;
  int page_size = qp(conn, "pageSize") ? atoi(qp(conn, "pageSize")) : 10;
  char *data = db_notify_my_list_json(ctx->auth_user_id, qp(conn, "readStatus"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result do_unread_count(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  long n = db_notify_unread_count(ctx->auth_user_id);
  char data[32];
  snprintf(data, sizeof(data), "%ld", n);
  return http_send_ok(conn, lang, data);  // data 为裸数字
}

// PUT /system/notify/message/read 标记已读（body.ids 数组）
static enum MHD_Result do_read(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long ids[256];
  int count = json_id_array(body, "ids", ids, 256);
  cJSON_Delete(body);
  // 空 ids 数组 → no-op 成功（对齐 NestJS markRead 的 In([]) 空更新返回 200）
  if (count <= 0) return http_send_ok(conn, lang, NULL);
  db_result_t r = db_notify_mark_read(ctx->auth_user_id, ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result do_read_all(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  db_result_t r = db_notify_mark_all_read(ctx->auth_user_id);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result do_delete_message(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  long ids[256];
  int count = parse_id_list(ids_str, ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_notify_delete_message(ctx->auth_user_id, ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// ========== 路由分发（主控在 router.c 调用）==========
enum MHD_Result register_notify_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/system/notify";
  size_t blen = strlen(base);
  int is_notify = strcmp(p, base) == 0 || strncmp(p, "/system/notify/", 15) == 0;
  if (!is_notify) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 全部端点需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;  // "" | "/template/list" | "/template/123" | "/send-test" | "/message/..."

  // 模板
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/template/list") == 0) return do_template_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/template") == 0) return do_template_save(conn, ctx, false);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/template") == 0) return do_template_save(conn, ctx, true);
  if (strncmp(rest, "/template/", 10) == 0) {
    const char *id_str = rest + 10;
    if (id_str[0] && !strchr(id_str, '/')) {
      if (strcmp(m, "GET") == 0) return do_template_one(conn, ctx, atol(id_str));
      if (strcmp(m, "DELETE") == 0) return do_template_delete(conn, ctx, id_str);
    }
  }

  // 发送测试
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/send-test") == 0) return do_send_test(conn, ctx);

  // 我的消息
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/message/my-list") == 0) return do_my_list(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/message/unread-count") == 0) return do_unread_count(conn, ctx);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/message/read") == 0) return do_read(conn, ctx);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/message/read-all") == 0) return do_read_all(conn, ctx);
  if (strcmp(m, "DELETE") == 0 && strncmp(rest, "/message/", 9) == 0) {
    const char *id_str = rest + 9;
    if (id_str[0] && !strchr(id_str, '/')) return do_delete_message(conn, ctx, id_str);
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

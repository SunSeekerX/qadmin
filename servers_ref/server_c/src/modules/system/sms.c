// sms 短信管理端点（渠道/模板 CRUD + 日志查询 + 发测试）。逐字对齐 NestJS sys_sms.controller.ts
// 所有端点鉴权：本文件内先跑 auth_guard 注入 ctx->auth_user_id，再 authz_require 判权限串
// 路由经 register_sms_routes 统一接入 router.c（签名对齐 register_mail_routes）
// 基路径 /system/sms；子路径 channel/* template/* log/list send-test
// 敏感字段 apiKey/apiSecret 编辑时为脱敏占位/空 → 各自保留原值（对齐 NestJS isMaskedOrEmpty）
#include "handlers.h"
#include "common/authz.h"
#include "modules/system/db_sms.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

static const char *json_str(cJSON *body, const char *key, const char *def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : def;
}

static long json_num(cJSON *body, const char *key, long def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  if (cJSON_IsNumber(it)) return (long)it->valuedouble;
  if (cJSON_IsString(it) && it->valuestring[0]) return atol(it->valuestring);
  return def;
}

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

static bool is_masked_or_empty(const char *v) {
  if (!v || !v[0]) return true;
  for (const char *p = v; *p; p++) if (*p != '*') return false;
  return true;
}

// ========== 渠道 ==========

static enum MHD_Result channel_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:sms-channel:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_sms_channel_list_json(q(conn, "signature"), q(conn, "status"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result channel_enabled_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  char *data = db_sms_channel_enabled_list_json();
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result channel_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:sms-channel:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char *data = db_sms_channel_one_json(id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result channel_add_or_update(struct MHD_Connection *conn, http_ctx_t *ctx, bool is_update) {
  const char *lang = ctx->accept_language;
  const char *perm = is_update ? "system:sms-channel:edit" : "system:sms-channel:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long id = is_update ? json_num(body, "id", 0) : 0;
  if (is_update && id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }

  const char *api_key = json_str(body, "apiKey", "");
  const char *api_secret = json_str(body, "apiSecret", "");
  // 编辑时密钥脱敏占位/空 → 各自保留原值（apiKey/apiSecret 独立判定）
  bool keep_key = is_update && is_masked_or_empty(api_key);
  bool keep_secret = is_update && is_masked_or_empty(api_secret);
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_sms_channel_add_or_update(
    id, json_str(body, "signature", ""), json_str(body, "code", ""), json_str(body, "apiUrl", ""),
    api_key, keep_key, api_secret, keep_secret,
    json_str(body, "status", "0"), json_str(body, "remark", ""), user_name);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result channel_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:sms-channel:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  long ids[256];
  int count = parse_id_list(ids_str, ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_sms_channel_delete(ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// ========== 模板 ==========

static enum MHD_Result template_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:sms-template:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_sms_template_list_json(q(conn, "code"), q(conn, "status"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result template_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:sms-template:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char *data = db_sms_template_one_json(id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result template_add_or_update(struct MHD_Connection *conn, http_ctx_t *ctx, bool is_update) {
  const char *lang = ctx->accept_language;
  const char *perm = is_update ? "system:sms-template:edit" : "system:sms-template:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long id = is_update ? json_num(body, "id", 0) : 0;
  if (is_update && id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }

  const char *code = json_str(body, "code", "");
  if (db_sms_template_code_exists(code, is_update ? id : 0)) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "模板编码已存在");
  }

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_sms_template_add_or_update(
    id, code, json_str(body, "name", ""), json_str(body, "content", ""),
    json_str(body, "apiTemplateId", ""), json_num(body, "channelId", 0),
    json_str(body, "status", "0"), json_str(body, "remark", ""), user_name);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result template_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:sms-template:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  long ids[256];
  int count = parse_id_list(ids_str, ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_sms_template_delete(ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// ========== 日志 / 发送 ==========

static enum MHD_Result log_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:sms-log:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_sms_log_list_json(q(conn, "mobile"), q(conn, "sendStatus"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// POST /system/sms/send-test 发测试短信（对齐 NestJS sendSms：取模板+渠道、渲染、落日志、返回结果）
// knownGap：实际短信网关发送器（debug/http/aliyun/tencent）未实现，本端记一条 send_status='2' 失败日志
static enum MHD_Result send_test(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:sms-template:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *mobile = json_str(body, "mobile", "");
  const char *template_code = json_str(body, "templateCode", "");

  sms_template_row_t tpl = db_sms_template_by_code(template_code);
  if (!tpl.found) {
    cJSON_Delete(body);
    if (tpl.content) free(tpl.content);
    return http_send_error(conn, lang, 500, "短信模板不存在或已停用");
  }
  sms_channel_row_t channel = db_sms_channel_by_id(tpl.channel_id);
  if (!channel.found) {
    cJSON_Delete(body);
    if (tpl.content) free(tpl.content);
    return http_send_error(conn, lang, 500, "短信渠道不存在或已停用");
  }
  // params 透传为 JSON 串落日志（模板 {key} 渲染暂不实现，落原始 content）
  cJSON *params = cJSON_GetObjectItem(body, "params");
  char *params_str = (params && cJSON_IsObject(params)) ? cJSON_PrintUnformatted(params) : NULL;
  const char *send_err = "短信发送器未实现（server_c knownGap）";
  db_sms_log_insert(channel.id, tpl.id, template_code, mobile, tpl.content ? tpl.content : "",
                    params_str ? params_str : "", "2", send_err);
  if (params_str) free(params_str);
  cJSON_Delete(body);
  if (tpl.content) free(tpl.content);

  cJSON *res = cJSON_CreateObject();
  cJSON_AddBoolToObject(res, "success", false);
  cJSON_AddStringToObject(res, "error", send_err);
  char *data = cJSON_PrintUnformatted(res);
  cJSON_Delete(res);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// ========== 路由分发（主控在 router.c 调用）==========
enum MHD_Result register_sms_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/system/sms";
  size_t blen = strlen(base);
  int is_sms = strcmp(p, base) == 0 || strncmp(p, "/system/sms/", 12) == 0;
  if (!is_sms) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;  // "" | "/channel/list" | "/channel/123" ...

  // ----- 渠道 -----
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/channel/list") == 0) return channel_list(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/channel/enabled-list") == 0) return channel_enabled_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/channel") == 0) return channel_add_or_update(conn, ctx, false);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/channel") == 0) return channel_add_or_update(conn, ctx, true);
  if (strncmp(rest, "/channel/", 9) == 0 && rest[9] && !strchr(rest + 9, '/')) {
    if (strcmp(m, "GET") == 0) return channel_one(conn, ctx, atol(rest + 9));
    if (strcmp(m, "DELETE") == 0) return channel_delete(conn, ctx, rest + 9);
  }

  // ----- 模板 -----
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/template/list") == 0) return template_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/template") == 0) return template_add_or_update(conn, ctx, false);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/template") == 0) return template_add_or_update(conn, ctx, true);
  if (strncmp(rest, "/template/", 10) == 0 && rest[10] && !strchr(rest + 10, '/')) {
    if (strcmp(m, "GET") == 0) return template_one(conn, ctx, atol(rest + 10));
    if (strcmp(m, "DELETE") == 0) return template_delete(conn, ctx, rest + 10);
  }

  // ----- 日志 / 发送 -----
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/log/list") == 0) return log_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/send-test") == 0) return send_test(conn, ctx);

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

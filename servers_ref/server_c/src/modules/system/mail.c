// mail 邮件管理端点（账号/模板 CRUD + 日志查询 + 发测试）。逐字对齐 NestJS sys_mail.controller.ts
// 所有端点鉴权：本文件内先跑 auth_guard 注入 ctx->auth_user_id，再 authz_require 判权限串
// 路由经 register_mail_routes 统一接入 router.c（签名对齐 register_notice_routes）
// 基路径 /system/mail；子路径 account/* template/* log/list send-test
// 敏感字段 password 编辑时为脱敏占位/空（^\*+$ 或空）→ 保留原值（对齐 NestJS isMaskedOrEmpty）
#include "handlers.h"
#include "common/authz.h"
#include "modules/system/db_mail.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// 取查询参数（缺失返回 NULL）
static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// body JSON 取字符串字段（缺失/null → def）
static const char *json_str(cJSON *body, const char *key, const char *def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : def;
}

// body JSON 取数字（缺失 → def；字符串数字也接受）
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

// 脱敏占位/空判定（对齐 isMaskedOrEmpty：空串或纯 * 串视为「不修改」）
static bool is_masked_or_empty(const char *v) {
  if (!v || !v[0]) return true;
  for (const char *p = v; *p; p++) if (*p != '*') return false;
  return true;
}

// ========== 账号 ==========

static enum MHD_Result account_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:mail-account:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_mail_account_list_json(q(conn, "mail"), q(conn, "status"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result account_enabled_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  char *data = db_mail_account_enabled_list_json();
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result account_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:mail-account:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char *data = db_mail_account_one_json(id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result account_add_or_update(struct MHD_Connection *conn, http_ctx_t *ctx, bool is_update) {
  const char *lang = ctx->accept_language;
  const char *perm = is_update ? "system:mail-account:edit" : "system:mail-account:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long id = is_update ? json_num(body, "id", 0) : 0;
  if (is_update && id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  // ReqAddSysMailAccount: mail/host @IsString(必填); port @IsNumber(必填)
  if (!req_str(body, "mail") || !req_str(body, "host") || !cJSON_IsNumber(cJSON_GetObjectItem(body, "port"))) {
    cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }

  const char *password = json_str(body, "password", "");
  // 新增时密码原样落库；编辑时脱敏占位/空 → keep_password 保留原值
  bool keep_password = is_update && is_masked_or_empty(password);
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_mail_account_add_or_update(
    id, json_str(body, "name", ""), json_str(body, "mail", ""), json_str(body, "username", ""),
    password, keep_password, json_str(body, "host", ""), json_num(body, "port", 465),
    json_str(body, "ssl", "1"), json_str(body, "status", "0"), json_str(body, "remark", ""), user_name);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result account_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:mail-account:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  long ids[256];
  int count = parse_id_list(ids_str, ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_mail_account_delete(ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// ========== 模板 ==========

static enum MHD_Result template_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:mail-template:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_mail_template_list_json(q(conn, "code"), q(conn, "status"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result template_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:mail-template:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char *data = db_mail_template_one_json(id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result template_add_or_update(struct MHD_Connection *conn, http_ctx_t *ctx, bool is_update) {
  const char *lang = ctx->accept_language;
  const char *perm = is_update ? "system:mail-template:edit" : "system:mail-template:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long id = is_update ? json_num(body, "id", 0) : 0;
  if (is_update && id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  // ReqAddSysMailTemplate: code/title/content @IsString(必填)
  if (!req_str(body, "code") || !req_str(body, "title") || !req_str(body, "content")) {
    cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }

  const char *code = json_str(body, "code", "");
  // 编码排重（add: 任意存在即冲突；edit: 排除自身）
  if (db_mail_template_code_exists(code, is_update ? id : 0)) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "模板编码已存在");
  }

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_mail_template_add_or_update(
    id, code, json_str(body, "name", ""), json_str(body, "nickname", ""),
    json_str(body, "title", ""), json_str(body, "content", ""), json_num(body, "accountId", 0),
    json_str(body, "status", "0"), json_str(body, "remark", ""), user_name);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result template_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:mail-template:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  long ids[256];
  int count = parse_id_list(ids_str, ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_mail_template_delete(ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// ========== 日志 / 发送 ==========

static enum MHD_Result log_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:mail-log:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_mail_log_list_json(q(conn, "toMail"), q(conn, "sendStatus"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// POST /system/mail/send-test 发测试邮件（对齐 NestJS send：取模板+账号、渲染、落日志、返回结果）
// knownGap：实际 SMTP 投递发送器未实现，本端记一条 send_status='2' 失败日志（错误 SMTP_SENDER_NOT_IMPLEMENTED）
static enum MHD_Result send_test(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:mail-template:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *to = json_str(body, "to", "");
  const char *template_code = json_str(body, "templateCode", "");

  mail_template_row_t tpl = db_mail_template_by_code(template_code);
  if (!tpl.found) {
    cJSON_Delete(body);
    if (tpl.content) free(tpl.content);
    return http_send_error(conn, lang, 500, "邮件模板不存在或已停用");
  }
  mail_account_row_t acc = db_mail_account_by_id(tpl.account_id);
  if (!acc.found) {
    cJSON_Delete(body);
    if (tpl.content) free(tpl.content);
    return http_send_error(conn, lang, 500, "邮箱账号不存在或已停用");
  }
  // 模板渲染（{key}→params[key]）暂不实现，落原始 title/content（knownGap）
  const char *send_err = "SMTP 发送器未实现（server_c knownGap）";
  db_mail_log_insert(acc.id, tpl.id, template_code, to, tpl.title, tpl.content ? tpl.content : "", "2", send_err);
  cJSON_Delete(body);
  if (tpl.content) free(tpl.content);

  // 返回发送结果信封（{ success:false, error }），对齐 NestJS send 返回 MailSendResult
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
enum MHD_Result register_mail_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/system/mail";
  size_t blen = strlen(base);
  int is_mail = strcmp(p, base) == 0 || strncmp(p, "/system/mail/", 13) == 0;
  if (!is_mail) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 所有 mail 端点均需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;  // "" | "/account/list" | "/account/123" ...

  // ----- 账号 -----
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/account/list") == 0) return account_list(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/account/enabled-list") == 0) return account_enabled_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/account") == 0) return account_add_or_update(conn, ctx, false);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/account") == 0) return account_add_or_update(conn, ctx, true);
  if (strncmp(rest, "/account/", 9) == 0 && rest[9] && !strchr(rest + 9, '/')) {
    if (strcmp(m, "GET") == 0) return account_one(conn, ctx, atol(rest + 9));
    if (strcmp(m, "DELETE") == 0) return account_delete(conn, ctx, rest + 9);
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

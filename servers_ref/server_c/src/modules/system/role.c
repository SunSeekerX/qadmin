// sys_role 角色管理端点（CRUD + dataScope + changeStatus + authUser 授权）
// 路径/字段/SQL 逻辑逐字对齐 NestJS sys_role.controller.ts + sys_role.service.ts
// 鉴权：每个 mutating 端点入口调 authz_require(权限串)；列表端点按 system:role:query 守卫
// 关联 sys_role_menu/sys_role_dept/sys_user_role 用 delete+insert（见 db_role.c）
// 改角色/数据权限/授权后 clearUserSessionCache 相关用户
//
// 路由接入：本文件导出 register_role_routes(conn, ctx, &matched)，匹配本模块路径则内部跑
// auth_guard(JWT 守卫) + 权限串守卫并返回响应、置 *matched=true；主控在 router.c 统一调用。
#include "handlers.h"
#include "common/authz.h"
#include "common/db_rbac.h"
#include "modules/monitor/db_monlog.h"
#include "common/env.h"
#include "common/http.h"
#include "common/time_util.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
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

// 从 body JSON 取 long 数组到 out（最多 max），返回数量
static int json_long_array(cJSON *body, const char *key, long *out, int max) {
  int n = 0;
  cJSON *arr = cJSON_GetObjectItem(body, key);
  if (cJSON_IsArray(arr)) {
    cJSON *item = NULL;
    cJSON_ArrayForEach(item, arr) {
      if (n >= max) break;
      if (cJSON_IsNumber(item)) out[n++] = (long)item->valuedouble;
    }
  }
  return n;
}

// 取 body 字符串字段（缺失返回 def）
static const char *json_str(cJSON *body, const char *key, const char *def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : def;
}

// 取 body 数字字段（缺失返回 def）
static long json_num(cJSON *body, const char *key, long def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return cJSON_IsNumber(it) ? (long)it->valuedouble : def;
}

// 取 body 布尔字段（缺失返回 def）
static int json_bool(cJSON *body, const char *key, int def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  if (cJSON_IsBool(it)) return cJSON_IsTrue(it) ? 1 : 0;
  return def;
}

// 角色存在且属当前租户校验 + 超管保护（编辑/数据权限/改状态/删除/授权前置）。
// 返回 NULL 通过；否则返回错误信封并置 *handled
static const char *assert_editable(http_ctx_t *ctx, long role_id) {
  char *one = db_role_one_json(role_id, eff_tenant(ctx));
  int exists = (one && strcmp(one, "null") != 0);
  free(one);
  if (!exists) return "NOT_FOUND_ROLE";   // 占位内部码：角色不存在或不属当前租户
  if (db_role_is_super(role_id)) return "FORBIDDEN";
  return NULL;
}

// 发送角色不存在/受保护类错误。code "NOT_FOUND_ROLE" → 500 common.fail；"FORBIDDEN" → 403
static enum MHD_Result send_assert_error(struct MHD_Connection *conn, const char *lang, const char *err) {
  if (strcmp(err, "FORBIDDEN") == 0) return http_send_biz_error(conn, lang, "FORBIDDEN");
  return http_send_error(conn, lang, 500, "角色不存在或不属于当前租户");
}

// 同租户校验（对齐 NestJS assertRoleAndUsersSameTenant）：角色与所有待操作用户都须属当前租户。
// 返回 NULL 通过；否则返回错误信息串（由调用方以 500 下发）。tenant<0(未启用)时直通
static const char *assert_role_users_same_tenant(http_ctx_t *ctx, long role_id, const long *user_ids, int count) {
  long t = eff_tenant(ctx);
  if (t < 0) return NULL;
  char *one = db_role_one_json(role_id, t);
  int role_ok = (one && strcmp(one, "null") != 0);
  free(one);
  if (!role_ok) return "角色不存在或不属于当前租户";
  for (int i = 0; i < count; i++)
    if (!db_user_exists_in_tenant(user_ids[i], t)) return "存在不属于当前租户的用户，操作被拒绝";
  return NULL;
}

// ========== 各端点 ==========

// 新增/编辑角色（add: roleId 无；update: 有 roleId）
static enum MHD_Result do_add_or_update(struct MHD_Connection *conn, http_ctx_t *ctx, int is_update) {
  const char *lang = ctx->accept_language;
  const char *perm = is_update ? "system:role:edit" : "system:role:add";
  const char *perms[] = { perm };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  // ReqAddSysRole: roleName/roleKey/status @IsString(必填); roleSort @IsNumber(必填);
  //   menuCheckStrictly/deptCheckStrictly @IsBoolean(必填); menuIds 必须数组（NestJS DTO 报 "menuIds 必须是数组"）
  {
    cJSON *rn = cJSON_GetObjectItem(body, "roleName");
    cJSON *rk = cJSON_GetObjectItem(body, "roleKey");
    cJSON *rs = cJSON_GetObjectItem(body, "roleSort");
    cJSON *st = cJSON_GetObjectItem(body, "status");
    cJSON *mcs = cJSON_GetObjectItem(body, "menuCheckStrictly");
    cJSON *dcs = cJSON_GetObjectItem(body, "deptCheckStrictly");
    cJSON *mids = cJSON_GetObjectItem(body, "menuIds");
    if (!cJSON_IsString(rn) || !cJSON_IsString(rk) || !cJSON_IsNumber(rs) || !cJSON_IsString(st)
        || !cJSON_IsBool(mcs) || !cJSON_IsBool(dcs) || !cJSON_IsArray(mids)) {
      cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
    }
    // roleKey 非空（对齐 NestJS DTO @IsNotEmpty）：空串会短路唯一去重（db_role_key_exists 空串直接返 false），必须从入口挡掉
    if (!rk->valuestring[0]) {
      cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
    }
    // roleName 最大长度 30（对齐 NestJS DTO @MaxLength(30) / varchar(30)）
    if (strlen(rn->valuestring) > 30) {
      cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
    }
  }

  long role_id = json_num(body, "roleId", 0);
  if (is_update && role_id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }

  if (is_update) {
    const char *aerr = assert_editable(ctx, role_id);
    if (aerr) { cJSON_Delete(body); return send_assert_error(conn, lang, aerr); }
    // 编辑：roleKey 在当前租户唯一但排除自身（防把当前角色改成与他人相同的权限字符）
    if (db_role_key_exists_excluding(json_str(body, "roleKey", ""), eff_tenant(ctx), role_id)) {
      cJSON_Delete(body); return http_send_error(conn, lang, 500, "角色权限字符已存在，请更换");
    }
  } else {
    // 新增：roleKey 在当前租户内唯一（仅比对未删除行），重复抛业务异常
    if (db_role_key_exists(json_str(body, "roleKey", ""), eff_tenant(ctx))) {
      cJSON_Delete(body); return http_send_error(conn, lang, 500, "角色权限字符已存在，请更换");
    }
  }

  long menu_ids[512];
  int menu_count = json_long_array(body, "menuIds", menu_ids, 512);
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));

  db_result_t r = db_role_add_or_update(
    is_update ? role_id : 0,
    json_str(body, "roleName", ""), json_str(body, "roleKey", ""),
    json_num(body, "roleSort", 0), json_str(body, "status", "0"),
    json_str(body, "remark", ""), json_bool(body, "menuCheckStrictly", 1),
    user_name, eff_tenant(ctx), menu_ids, menu_count);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);

  // 编辑角色后失效该角色下用户登录态；新增无关联用户
  if (is_update) {
    long uids[1024];
    long rids[1] = { role_id };
    int n = db_user_ids_by_roles(rids, 1, uids, 1024);
    for (int i = 0; i < n; i++) authz_clear_user_session_cache(uids[i]);
  }
  // @Log 操作审计（新增 businessType="2" / 修改 "3"）
  db_oper_log_insert("角色管理", is_update ? "3" : "2",
    is_update ? "RoleController.update()" : "RoleController.add()",
    ctx->method, user_name, "", ctx->path, ctx->client_ip, ctx->body, 0, "");
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result do_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perms[] = { "system:role:query" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  // 日期范围（前端 params[beginTime]/params[endTime] 为业务时区串）→ UTC（DB 存 UTC，禁裸串直比）
  const char *begin_in = q(conn, "params[beginTime]");
  const char *end_in = q(conn, "params[endTime]");
  char lo[20], hi[20];
  const char *begin_use = (begin_in && biz_begin_to_utc(begin_in, g_env.biz_timezone, lo, sizeof(lo))) ? lo : NULL;
  const char *end_use = (end_in && biz_end_inclusive_to_utc(end_in, g_env.biz_timezone, hi, sizeof(hi))) ? hi : NULL;
  char *data = db_role_list_json(
    q(conn, "roleName"), q(conn, "roleKey"), q(conn, "status"),
    begin_use, end_use,
    eff_tenant(ctx), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result do_one(struct MHD_Connection *conn, http_ctx_t *ctx, long role_id) {
  const char *lang = ctx->accept_language;
  const char *perms[] = { "system:role:query" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char *data = db_role_one_json(role_id, eff_tenant(ctx));
  enum MHD_Result ret = http_send_ok(conn, lang, data);  // null → data:null
  free(data);
  return ret;
}

static enum MHD_Result do_data_scope(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perms[] = { "system:role:edit" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long role_id = json_num(body, "roleId", 0);
  const char *aerr = assert_editable(ctx, role_id);
  if (aerr) { cJSON_Delete(body); return send_assert_error(conn, lang, aerr); }

  long dept_ids[512];
  int dept_count = json_long_array(body, "deptIds", dept_ids, 512);
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));

  db_result_t r = db_role_data_scope(role_id, json_str(body, "dataScope", "1"),
                                     json_bool(body, "deptCheckStrictly", 1),
                                     user_name, eff_tenant(ctx), dept_ids, dept_count);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);

  long uids[1024];
  long rids[1] = { role_id };
  int n = db_user_ids_by_roles(rids, 1, uids, 1024);
  for (int i = 0; i < n; i++) authz_clear_user_session_cache(uids[i]);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result do_change_status(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perms[] = { "system:role:edit" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long role_id = json_num(body, "roleId", 0);
  const char *aerr = assert_editable(ctx, role_id);
  if (aerr) { cJSON_Delete(body); return send_assert_error(conn, lang, aerr); }

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_role_change_status(role_id, json_str(body, "status", ""), user_name, eff_tenant(ctx));
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);

  long uids[1024];
  long rids[1] = { role_id };
  int n = db_user_ids_by_roles(rids, 1, uids, 1024);
  for (int i = 0; i < n; i++) authz_clear_user_session_cache(uids[i]);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result do_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perms[] = { "system:role:remove" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  long role_ids[256];
  int count = parse_id_list(ids_str, role_ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  // 每个角色超管保护
  for (int i = 0; i < count; i++) {
    if (db_role_is_super(role_ids[i])) return http_send_biz_error(conn, lang, "FORBIDDEN");
  }
  // 删除前先取受影响用户（删除后关联仍在，cancel 才删关联；软删角色不动 sys_user_role）
  long uids[1024];
  int n = db_user_ids_by_roles(role_ids, count, uids, 1024);
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_role_delete(role_ids, count, user_name, eff_tenant(ctx));
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  for (int i = 0; i < n; i++) authz_clear_user_session_cache(uids[i]);
  // @Log 操作审计（删除 businessType="4"）
  db_oper_log_insert("角色管理", "4", "RoleController.delete()",
    ctx->method, user_name, "", ctx->path, ctx->client_ip, "", 0, "");
  return http_send_ok(conn, lang, NULL);
}

// 角色下用户列表（allocated reverse=0 / unallocated reverse=1）
static enum MHD_Result do_auth_user_list(struct MHD_Connection *conn, http_ctx_t *ctx, int reverse) {
  const char *lang = ctx->accept_language;
  const char *perms[] = { "system:role:query" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  long role_id = q(conn, "roleId") ? atol(q(conn, "roleId")) : 0;
  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_role_alloc_user_list_json(role_id, reverse != 0, q(conn, "userName"),
                                            q(conn, "phonenumber"), eff_tenant(ctx), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// 单个取消授权（body: roleId/userId）
static enum MHD_Result do_cancel(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perms[] = { "system:role:edit" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long role_id = json_num(body, "roleId", 0);
  long user_id = json_num(body, "userId", 0);
  cJSON_Delete(body);
  // 同租户校验（角色与用户都须属当前租户）
  long chk_uids[1] = { user_id };
  const char *terr = assert_role_users_same_tenant(ctx, role_id, chk_uids, 1);
  if (terr) return http_send_error(conn, lang, 500, terr);
  if (db_role_is_super(role_id)) return http_send_biz_error(conn, lang, "FORBIDDEN");

  long uids[1] = { user_id };
  db_result_t r = db_role_cancel_users(role_id, uids, 1, eff_tenant(ctx));
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  authz_clear_user_session_cache(user_id);
  return http_send_ok(conn, lang, NULL);
}

// 批量取消授权（query: roleId, userIds=1,2,3）
static enum MHD_Result do_cancel_all(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perms[] = { "system:role:edit" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  long role_id = q(conn, "roleId") ? atol(q(conn, "roleId")) : 0;
  long uids[1024];
  int n = parse_id_list(q(conn, "userIds"), uids, 1024);
  // 同租户校验（角色与所有用户都须属当前租户）
  const char *terr = assert_role_users_same_tenant(ctx, role_id, uids, n);
  if (terr) return http_send_error(conn, lang, 500, terr);
  if (db_role_is_super(role_id)) return http_send_biz_error(conn, lang, "FORBIDDEN");
  db_result_t r = db_role_cancel_users(role_id, uids, n, eff_tenant(ctx));
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  for (int i = 0; i < n; i++) authz_clear_user_session_cache(uids[i]);
  return http_send_ok(conn, lang, NULL);
}

// 给角色分配用户（query: roleId, userIds=1,2,3）
static enum MHD_Result do_select_all(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perms[] = { "system:role:edit" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  long role_id = q(conn, "roleId") ? atol(q(conn, "roleId")) : 0;
  long uids[1024];
  int n = parse_id_list(q(conn, "userIds"), uids, 1024);
  // 同租户校验（角色与所有用户都须属当前租户）
  const char *terr = assert_role_users_same_tenant(ctx, role_id, uids, n);
  if (terr) return http_send_error(conn, lang, 500, terr);
  if (db_role_is_super(role_id)) return http_send_biz_error(conn, lang, "FORBIDDEN");
  db_result_t r = db_role_select_users(role_id, uids, n, eff_tenant(ctx));
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  for (int i = 0; i < n; i++) authz_clear_user_session_cache(uids[i]);
  return http_send_ok(conn, lang, NULL);
}

// ========== 路由分发（主控在 router.c 调用）==========
// 匹配本模块路径则跑 auth_guard + 对应 handler，置 *matched=true 并返回响应；
// 未匹配则 *matched=false（router 继续后续分发）。path 已剥离 api_global_prefix。
enum MHD_Result register_role_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/system/role";
  size_t blen = strlen(base);
  int is_role = strcmp(p, base) == 0 || strncmp(p, "/system/role/", 13) == 0;
  if (!is_role) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 所有 role 端点均需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;  // "" | "/list" | "/123" | "/authUser/..."

  // 固定子路径（先于参数化路径匹配）
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return do_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && rest[0] == '\0') return do_add_or_update(conn, ctx, 0);
  if (strcmp(m, "PUT") == 0 && rest[0] == '\0') return do_add_or_update(conn, ctx, 1);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/dataScope") == 0) return do_data_scope(conn, ctx);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/changeStatus") == 0) return do_change_status(conn, ctx);

  // authUser 授权子路由
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/authUser/allocatedList") == 0) return do_auth_user_list(conn, ctx, 0);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/authUser/unallocatedList") == 0) return do_auth_user_list(conn, ctx, 1);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/authUser/cancel") == 0) return do_cancel(conn, ctx);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/authUser/cancelAll") == 0) return do_cancel_all(conn, ctx);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/authUser/selectAll") == 0) return do_select_all(conn, ctx);

  // 参数化路径 /system/role/{id}（rest 形如 "/123" 或 "/1,2,3"）
  if (rest[0] == '/' && rest[1] != '\0' && !strchr(rest + 1, '/')) {
    const char *id_str = rest + 1;
    if (strcmp(m, "GET") == 0) return do_one(conn, ctx, atol(id_str));
    if (strcmp(m, "DELETE") == 0) return do_delete(conn, ctx, id_str);
  }

  // 路径属本模块但 method/子路径不匹配
  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

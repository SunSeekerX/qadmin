// sys_dept 管理端点（CRUD + 树）。逐字对齐 NestJS sys_dept.controller.ts
// 所有端点鉴权：本文件内先跑 auth_guard 注入 ctx->auth_user_id，再 authz_require 判权限串
// 列表/树端点按需 authz_data_scope 拼 WHERE。路由经 register_dept_routes 统一接入 router.c
#include "handlers.h"
#include "common/authz.h"
#include "common/db_rbac.h"
#include "modules/monitor/db_monlog.h"
#include "common/env.h"

#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// 租户过滤口径：tenant_enable 时按登录租户，否则 -1(不过滤)
static long req_tenant(http_ctx_t *ctx) {
  return g_env.tenant_enable ? ctx->auth_tenant_id : -1;
}

// body JSON 取整数（缺失/null → def）
static long body_long(cJSON *b, const char *k, long def) {
  cJSON *v = b ? cJSON_GetObjectItem(b, k) : NULL;
  if (cJSON_IsNumber(v)) return (long)v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring[0]) return atol(v->valuestring);
  return def;
}

// body JSON 取字符串（缺失/null → ""）
static const char *body_str(cJSON *b, const char *k) {
  cJSON *v = b ? cJSON_GetObjectItem(b, k) : NULL;
  return cJSON_IsString(v) ? v->valuestring : "";
}

// body 字段存在但非数字（含非数字串/数组/对象）→ 类型非法（对齐 @IsNumber，不做隐式转换）
static bool bad_number(cJSON *b, const char *k) {
  cJSON *v = b ? cJSON_GetObjectItem(b, k) : NULL;
  if (!v || cJSON_IsNull(v)) return false;
  return !cJSON_IsNumber(v);
}

// 取 path 中 prefix 之后的整数（prefix 须为 path 前缀）
static long path_tail_id(const char *path, const char *prefix) {
  size_t plen = strlen(prefix);
  if (strncmp(path, prefix, plen) != 0) return 0;
  return atol(path + plen);
}

// 新增/编辑公共体（addOrUpdate）。is_update 决定走编辑分支
static enum MHD_Result do_add_or_update(struct MHD_Connection *conn, http_ctx_t *ctx, bool is_update) {
  const char *lang = ctx->accept_language;
  const char *perm = is_update ? "system:dept:edit" : "system:dept:add";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  // ReqAddSysDept: deptName @IsString(必填); orderNum @IsNumber(必填); parentDeptId/leader/... @IsOptional
  cJSON *dn = cJSON_GetObjectItem(body, "deptName");
  cJSON *on = cJSON_GetObjectItem(body, "orderNum");
  if (!cJSON_IsString(dn) || !cJSON_IsNumber(on) || bad_number(body, "parentId")) {
    cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }

  long dept_id = is_update ? body_long(body, "deptId", 0) : 0;
  long parent_id = body_long(body, "parentId", 0);
  long order_num = body_long(body, "orderNum", 0);
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));

  db_result_t r = db_dept_add_or_update(
    dept_id, parent_id, body_str(body, "deptName"), order_num,
    body_str(body, "leader"), body_str(body, "phone"), body_str(body, "email"),
    body_str(body, "status"), body_str(body, "remark"), user_name, req_tenant(ctx));
  cJSON_Delete(body);

  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // @Log 操作审计（新增 businessType="2" / 修改 "3"）
  db_oper_log_insert("部门管理", is_update ? "3" : "2",
    is_update ? "DeptController.update()" : "DeptController.add()",
    ctx->method, user_name, "", ctx->path, ctx->client_ip, ctx->body, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// GET /system/dept/list
static enum MHD_Result do_list(struct MHD_Connection *conn, http_ctx_t *ctx,
                               const char *dept_name, const char *status) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dept:query";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  char *data = db_dept_list_json(dept_name, status, req_tenant(ctx));
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /system/dept/treeselect（dataScope 别名 dept/user，对齐 @DataScope 默认）
static enum MHD_Result do_treeselect(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perms[] = { "system:dept:query", "system:user:add", "system:user:edit" };
  const char *errc = authz_require(ctx, perms, 3, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  char scope[2048];
  authz_data_scope(ctx, "dept", "user", scope, sizeof(scope));
  char *data = db_dept_treeselect_json(scope, req_tenant(ctx), true);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /system/dept/:deptId
static enum MHD_Result do_one(struct MHD_Connection *conn, http_ctx_t *ctx, long dept_id) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dept:query";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  char *data = db_dept_one_json(dept_id, req_tenant(ctx));
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /system/dept/list/exclude/:deptId
static enum MHD_Result do_out_list(struct MHD_Connection *conn, http_ctx_t *ctx, long dept_id) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dept:query";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  char *data = db_dept_out_list_json(dept_id, req_tenant(ctx));
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /system/dept/roleDeptTreeselect/:roleId → { depts, checkedKeys }
static enum MHD_Result do_role_dept_treeselect(struct MHD_Connection *conn, http_ctx_t *ctx, long role_id) {
  const char *lang = ctx->accept_language;
  const char *perms[] = { "system:role:query", "system:dept:query" };
  const char *errc = authz_require(ctx, perms, 2, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);

  char *depts = db_dept_treeselect_json(NULL, req_tenant(ctx), false);
  char *checked = db_dept_checked_keys_json(role_id, req_tenant(ctx));
  cJSON *data = cJSON_CreateObject();
  cJSON *depts_j = cJSON_Parse(depts);
  cJSON *checked_j = cJSON_Parse(checked);
  cJSON_AddItemToObject(data, "depts", depts_j ? depts_j : cJSON_CreateArray());
  cJSON_AddItemToObject(data, "checkedKeys", checked_j ? checked_j : cJSON_CreateArray());
  free(depts);
  free(checked);
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

// DELETE /system/dept/:deptId（先检查子部门引用）
static enum MHD_Result do_delete(struct MHD_Connection *conn, http_ctx_t *ctx, long dept_id) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dept:remove";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  if (db_dept_has_children(dept_id, req_tenant(ctx))) {
    return http_send_error(conn, lang, 500, "该部门下还存在其他部门，无法删除");
  }
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_dept_delete(dept_id, user_name, req_tenant(ctx));
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // @Log 操作审计（删除 businessType="4"）
  db_oper_log_insert("部门管理", "4", "DeptController.delete()",
    ctx->method, user_name, "", ctx->path, ctx->client_ip, "", 0, "");
  return http_send_ok(conn, lang, NULL);
}

// 取 query 参数（MHD GET 参数）
static const char *get_query_arg(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// 路由分发：匹配本模块端点则跑 auth_guard + 对应 handler，置 *matched=true 并返回响应
// 未匹配则 *matched=false（router 继续后续分发）
enum MHD_Result register_dept_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  // 是否本模块路径（/system/dept 或 /system/dept/...）
  int is_dept = strcmp(p, "/system/dept") == 0 || strncmp(p, "/system/dept/", 13) == 0;
  if (!is_dept) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 所有 dept 端点均需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  if (strcmp(m, "POST") == 0 && strcmp(p, "/system/dept") == 0) return do_add_or_update(conn, ctx, false);
  if (strcmp(m, "PUT") == 0 && strcmp(p, "/system/dept") == 0) return do_add_or_update(conn, ctx, true);

  if (strcmp(m, "GET") == 0) {
    if (strcmp(p, "/system/dept/list") == 0) {
      return do_list(conn, ctx, get_query_arg(conn, "deptName"), get_query_arg(conn, "status"));
    }
    if (strcmp(p, "/system/dept/treeselect") == 0) return do_treeselect(conn, ctx);
    if (strncmp(p, "/system/dept/list/exclude/", 26) == 0) {
      return do_out_list(conn, ctx, path_tail_id(p, "/system/dept/list/exclude/"));
    }
    if (strncmp(p, "/system/dept/roleDeptTreeselect/", 32) == 0) {
      return do_role_dept_treeselect(conn, ctx, path_tail_id(p, "/system/dept/roleDeptTreeselect/"));
    }
    // 兜底：/system/dept/:deptId
    long id = path_tail_id(p, "/system/dept/");
    if (id > 0) return do_one(conn, ctx, id);
  }

  if (strcmp(m, "DELETE") == 0) {
    long id = path_tail_id(p, "/system/dept/");
    if (id > 0) return do_delete(conn, ctx, id);
  }

  // 路径属本模块但 method/子路径不匹配
  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

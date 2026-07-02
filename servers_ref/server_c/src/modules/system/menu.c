// sys_menu CRUD 端点（system/menu）。逐字对齐 NestJS sys_menu.controller.ts
//   POST   /system/menu                          新增           system:menu:add
//   GET    /system/menu/list                     列表           system:menu:query
//   GET    /system/menu/treeselect               菜单树         menu:query|role:query|tenant:add|tenant:edit (OR)
//   GET    /system/menu/roleMenuTreeselect/:id    角色菜单树     role:query|menu:query (OR)
//   GET    /system/menu/list/exclude/:id          排除子树列表   system:menu:query
//   GET    /system/menu/:id                       单条           system:menu:query
//   PUT    /system/menu                           编辑           system:menu:edit
//   DELETE /system/menu/:id                       删除           system:menu:remove
//
// 所有端点需登录：register_menu_routes 内先跑 auth_guard 注入 auth_user_id，再 authz_require 判权限
#include "handlers.h"
#include "common/authz.h"
#include "common/db_rbac.h"
#include "modules/monitor/db_monlog.h"

#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// JSON 取字符串（缺失/null → def）
static const char *jstr(cJSON *o, const char *k, const char *def) {
  cJSON *v = cJSON_GetObjectItem(o, k);
  return (v && cJSON_IsString(v)) ? v->valuestring : def;
}
// JSON 取整数（缺失/null → def）
static long jint(cJSON *o, const char *k, long def) {
  cJSON *v = cJSON_GetObjectItem(o, k);
  return (v && cJSON_IsNumber(v)) ? (long)v->valuedouble : def;
}

// 把 perms 串包成 1 元数组传给 authz_require
static const char *err_for_perm(http_ctx_t *ctx, const char *perm) {
  const char *arr[1] = { perm };
  return authz_require(ctx, arr, 1, AUTHZ_OR);
}

// ===== 各端点 =====

static enum MHD_Result menu_add_or_update(struct MHD_Connection *conn, http_ctx_t *ctx, int is_update) {
  const char *lang = ctx->accept_language;
  const char *err = err_for_perm(ctx, is_update ? "system:menu:edit" : "system:menu:add");
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  // ReqAddSysMenu: menuName @IsString(必填); orderNum @IsNumber(必填); menuType @IsString(必填); parentId @IsOptional @IsNumber
  cJSON *mn = cJSON_GetObjectItem(body, "menuName");
  cJSON *on = cJSON_GetObjectItem(body, "orderNum");
  cJSON *mt = cJSON_GetObjectItem(body, "menuType");
  cJSON *pid = cJSON_GetObjectItem(body, "parentId");
  if (!cJSON_IsString(mn) || !cJSON_IsNumber(on) || !cJSON_IsString(mt)
      || (pid && !cJSON_IsNull(pid) && !cJSON_IsNumber(pid))) {
    cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }

  char cu_by[64];
  authz_current_user_name(ctx, cu_by, sizeof(cu_by));

  long menu_id = is_update ? jint(body, "menuId", 0) : 0;
  long parent_id = jint(body, "parentId", 0);
  char is_cache_buf[8];
  long ic = jint(body, "isCache", 0);
  snprintf(is_cache_buf, sizeof(is_cache_buf), "%ld", ic);

  db_result_t r = db_menu_add_or_update(
    menu_id, parent_id, jstr(body, "menuName", ""), jint(body, "orderNum", 0),
    jstr(body, "path", ""), jstr(body, "component", NULL), jstr(body, "query", NULL),
    (int)jint(body, "isFrame", 1), jstr(body, "menuType", ""), jstr(body, "visible", "0"),
    jstr(body, "status", "0"), jstr(body, "perms", NULL), jstr(body, "icon", "#"),
    is_cache_buf, jstr(body, "remark", ""), cu_by);
  cJSON_Delete(body);

  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);

  // 编辑菜单影响已分配该菜单的角色，失效相关用户登录态；新增无关联角色
  // 上限对齐 role.c 的 1024（菜单可被大量角色/用户持有，512 易静默截断导致部分用户登录态不失效）
  if (is_update) {
    long affected[1024];
    int n = db_menu_affected_user_ids(r.affected, affected, 1024);
    for (int i = 0; i < n; i++) authz_clear_user_session_cache(affected[i]);
  }
  // @Log 操作审计（新增 businessType="2" / 修改 "3"）
  db_oper_log_insert("菜单管理", is_update ? "3" : "2",
    is_update ? "MenuController.update()" : "MenuController.add()",
    ctx->method, cu_by, "", ctx->path, ctx->client_ip, ctx->body, 0, "");
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result menu_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = err_for_perm(ctx, "system:menu:query");
  if (err) return http_send_biz_error(conn, lang, err);
  const char *menu_name = MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, "menuName");
  const char *status = MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, "status");
  char *json = db_menu_list_json(menu_name, status);
  enum MHD_Result ret = http_send_ok(conn, lang, json);
  free(json);
  return ret;
}

static enum MHD_Result menu_treeselect(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  // 被角色分配菜单/租户套餐选菜单调用，按这些场景权限放行（OR）
  const char *perms[4] = { "system:menu:query", "system:role:query", "system:tenant:add", "system:tenant:edit" };
  const char *err = authz_require(ctx, perms, 4, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char *json = db_menu_treeselect_json();
  enum MHD_Result ret = http_send_ok(conn, lang, json);
  free(json);
  return ret;
}

static enum MHD_Result menu_role_tree(struct MHD_Connection *conn, http_ctx_t *ctx, long role_id) {
  const char *lang = ctx->accept_language;
  const char *perms[2] = { "system:role:query", "system:menu:query" };
  const char *err = authz_require(ctx, perms, 2, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char *menus = db_menu_treeselect_json();
  char *keys = db_menu_checked_keys_json(role_id);
  // data = { menus, checkedKeys }
  cJSON *data = cJSON_CreateObject();
  cJSON *m = cJSON_Parse(menus);
  cJSON *k = cJSON_Parse(keys);
  cJSON_AddItemToObject(data, "menus", m ? m : cJSON_CreateArray());
  cJSON_AddItemToObject(data, "checkedKeys", k ? k : cJSON_CreateArray());
  free(menus);
  free(keys);
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

static enum MHD_Result menu_out_list(struct MHD_Connection *conn, http_ctx_t *ctx, long menu_id) {
  const char *lang = ctx->accept_language;
  const char *err = err_for_perm(ctx, "system:menu:query");
  if (err) return http_send_biz_error(conn, lang, err);
  char *json = db_menu_out_list_json(menu_id);
  enum MHD_Result ret = http_send_ok(conn, lang, json);
  free(json);
  return ret;
}

static enum MHD_Result menu_one(struct MHD_Connection *conn, http_ctx_t *ctx, long menu_id) {
  const char *lang = ctx->accept_language;
  const char *err = err_for_perm(ctx, "system:menu:query");
  if (err) return http_send_biz_error(conn, lang, err);
  char *json = db_menu_one_json(menu_id);
  enum MHD_Result ret = http_send_ok(conn, lang, json);
  free(json);
  return ret;
}

static enum MHD_Result menu_delete(struct MHD_Connection *conn, http_ctx_t *ctx, long menu_id) {
  const char *lang = ctx->accept_language;
  const char *err = err_for_perm(ctx, "system:menu:remove");
  if (err) return http_send_biz_error(conn, lang, err);
  // 存在子菜单则拒绝（对齐 NestJS：该菜单下还存在其他菜单，无法删除）
  if (db_menu_has_children(menu_id)) return http_send_error(conn, lang, 500, "该菜单下还存在其他菜单，无法删除");

  char cu_by[64];
  authz_current_user_name(ctx, cu_by, sizeof(cu_by));
  long affected[1024];
  int n = 0;
  db_result_t r = db_menu_delete(menu_id, affected, 1024, &n);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  for (int i = 0; i < n; i++) authz_clear_user_session_cache(affected[i]);
  // @Log 操作审计（删除 businessType="4"）
  db_oper_log_insert("菜单管理", "4", "MenuController.delete()",
    ctx->method, cu_by, "", ctx->path, ctx->client_ip, "", 0, "");
  return http_send_ok(conn, lang, NULL);
}

// ===== 路由分发入口（主控在 router.c 接入）=====
// 匹配本模块路由：是则跑 auth_guard + 对应 handler、置 *matched=true 并返回结果；否则 *matched=false
enum MHD_Result register_menu_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  *matched = false;
  const char *lang = ctx->accept_language;
  const char *m = ctx->method;
  const char *p = ctx->path;
  if (strncmp(p, "/system/menu", 12) != 0) return MHD_NO; // 非本模块前缀，快速放行
  // 须是 /system/menu 或 /system/menu/...（避免误吞 /system/menuxxx）
  if (p[12] != '\0' && p[12] != '/') return MHD_NO;

  // 先确定是否命中本模块的某条路由（命中才跑 JWT 守卫）
  int is_collection = (p[12] == '\0'); // POST/PUT 用
  int hit = 0;
  if (is_collection && (strcmp(m, "POST") == 0 || strcmp(m, "PUT") == 0)) hit = 1;
  else if (!is_collection) {
    const char *sub = p + 12; // 形如 "/list" "/treeselect" "/123" "/list/exclude/9" "/roleMenuTreeselect/5"
    if (strcmp(m, "GET") == 0 &&
        (strcmp(sub, "/list") == 0 || strcmp(sub, "/treeselect") == 0 ||
         strncmp(sub, "/roleMenuTreeselect/", 20) == 0 || strncmp(sub, "/list/exclude/", 14) == 0 ||
         (sub[0] == '/' && sub[1] != '\0'))) hit = 1;
    else if (strcmp(m, "DELETE") == 0 && sub[0] == '/' && sub[1] != '\0') hit = 1;
  }
  if (!hit) return MHD_NO;

  *matched = true;
  // JWT 守卫：注入 auth_user_id / auth_tenant_id
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  if (is_collection) {
    if (strcmp(m, "POST") == 0) return menu_add_or_update(conn, ctx, 0);
    return menu_add_or_update(conn, ctx, 1); // PUT
  }

  const char *sub = p + 12;
  if (strcmp(m, "GET") == 0) {
    if (strcmp(sub, "/list") == 0) return menu_list(conn, ctx);
    if (strcmp(sub, "/treeselect") == 0) return menu_treeselect(conn, ctx);
    if (strncmp(sub, "/roleMenuTreeselect/", 20) == 0) return menu_role_tree(conn, ctx, atol(sub + 20));
    if (strncmp(sub, "/list/exclude/", 14) == 0) return menu_out_list(conn, ctx, atol(sub + 14));
    return menu_one(conn, ctx, atol(sub + 1)); // /:menuId
  }
  if (strcmp(m, "DELETE") == 0) return menu_delete(conn, ctx, atol(sub + 1));

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

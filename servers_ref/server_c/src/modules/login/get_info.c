// getInfo / getRouters 端点（JWT 守卫已在 router 层跑过，ctx->auth_user_id 已注入）
// 对齐 NestJS LoginService.getInfo / getRouterByUser
#include "handlers.h"
#include "common/db.h"

#include <cjson/cJSON.h>
#include <stdlib.h>
#include <string.h>

enum MHD_Result handle_get_info(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  long user_id = ctx->auth_user_id;

  db_user_info_t info = db_find_user_info(user_id);
  if (!info.found) return http_send_biz_error(conn, lang, "USER_INFO_CHANGED");

  char role_keys[16][64];
  int rk_n = db_find_role_keys(user_id, role_keys, 16);
  long role_ids[16];
  int ri_n = db_find_role_ids(user_id, role_ids, 16);

  int is_admin = 0;
  for (int i = 0; i < rk_n; i++) if (strcmp(role_keys[i], "admin") == 0) is_admin = 1;

  // permissions
  cJSON *perms;
  if (is_admin) {
    perms = cJSON_CreateArray();
    cJSON_AddItemToArray(perms, cJSON_CreateString("*:*:*"));
  } else if (rk_n == 0) {
    perms = cJSON_CreateArray();
  } else {
    char *pj = db_perms_by_roles_json(role_ids, ri_n);
    perms = cJSON_Parse(pj);
    free(pj);
    if (!perms) perms = cJSON_CreateArray();
  }

  // roles（role_key 数组）
  cJSON *roles = cJSON_CreateArray();
  for (int i = 0; i < rk_n; i++) cJSON_AddItemToArray(roles, cJSON_CreateString(role_keys[i]));

  // user 对象（userId/userName/nickName/deptId/deptName + avatar/email/phonenumber/sex 供前端导航栏与个人中心）
  cJSON *user = cJSON_CreateObject();
  cJSON_AddNumberToObject(user, "userId", (double)info.user_id);
  cJSON_AddStringToObject(user, "userName", info.user_name);
  cJSON_AddStringToObject(user, "nickName", info.nick_name);
  if (info.dept_id) cJSON_AddNumberToObject(user, "deptId", (double)info.dept_id);
  cJSON_AddStringToObject(user, "deptName", info.dept_name);
  cJSON_AddStringToObject(user, "avatar", info.avatar);
  cJSON_AddStringToObject(user, "email", info.email);
  cJSON_AddStringToObject(user, "phonenumber", info.phonenumber);
  cJSON_AddStringToObject(user, "sex", info.sex);

  // 返回结构 { permissions, roles, user }，经信封包进 data 顶层字段
  // 对齐 NestJS：getInfo 返回值由全局拦截器统一包成 { code, msg, data: { permissions, roles, user } }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "permissions", perms);
  cJSON_AddItemToObject(data, "roles", roles);
  cJSON_AddItemToObject(data, "user", user);

  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

enum MHD_Result handle_get_routers(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  long user_id = ctx->auth_user_id;

  char role_keys[16][64];
  int rk_n = db_find_role_keys(user_id, role_keys, 16);
  long role_ids[16];
  int ri_n = db_find_role_ids(user_id, role_ids, 16);

  int is_admin = 0;
  for (int i = 0; i < rk_n; i++) if (strcmp(role_keys[i], "admin") == 0) is_admin = 1;

  if (!is_admin && ri_n == 0) {
    return http_send_ok(conn, lang, "[]");
  }
  char *tree = db_router_tree_json(is_admin, role_ids, ri_n);
  // getRouters 返回 { code, msg, data: [...] }
  enum MHD_Result ret = http_send_ok(conn, lang, tree);
  free(tree);
  return ret;
}

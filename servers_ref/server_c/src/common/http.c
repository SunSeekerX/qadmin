// 响应信封实现，对齐 NestJS AjaxResult + filter.ts 的 code/HTTP 映射
#include "common/http.h"
#include "common/i18n_catalog.h"

#include <cjson/cJSON.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

// ===== 响应观测（线程局部，MHD thread-per-connection 每请求一线程）=====
static __thread int g_obs_http_status = 200;
static __thread int g_obs_body_code = 200;
static __thread char g_obs_msg[512] = "";

void http_obs_reset(void) {
  g_obs_http_status = 200;
  g_obs_body_code = 200;
  g_obs_msg[0] = '\0';
}

void http_obs_get(int *http_status, int *body_code, char *msg, int msg_size) {
  if (http_status) *http_status = g_obs_http_status;
  if (body_code) *body_code = g_obs_body_code;
  if (msg) snprintf(msg, msg_size, "%s", g_obs_msg);
}

// 记录信封 code/msg（envelope 构造处调用）
static void obs_set_body(int body_code, const char *msg) {
  g_obs_body_code = body_code;
  snprintf(g_obs_msg, sizeof(g_obs_msg), "%s", msg ? msg : "");
}

enum MHD_Result http_send_json(struct MHD_Connection *conn, int http_status, const char *json) {
  g_obs_http_status = http_status;  // 观测真实 HTTP 状态
  struct MHD_Response *resp = MHD_create_response_from_buffer(
      strlen(json), (void *)json, MHD_RESPMEM_MUST_COPY);
  MHD_add_response_header(resp, "Content-Type", "application/json; charset=utf-8");
  MHD_add_response_header(resp, "Access-Control-Allow-Origin", "*");
  enum MHD_Result ret = MHD_queue_response(conn, http_status, resp);
  MHD_destroy_response(resp);
  return ret;
}

enum MHD_Result http_send_ok(struct MHD_Connection *conn, const char *lang, const char *data_json) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "code", 200);
  cJSON_AddStringToObject(root, "msg", i18n_t(lang, "common.success"));
  obs_set_body(200, i18n_t(lang, "common.success"));
  if (data_json) {
    cJSON *data = cJSON_Parse(data_json);
    if (data) cJSON_AddItemToObject(root, "data", data);
  }
  char *s = cJSON_PrintUnformatted(root);
  enum MHD_Result ret = http_send_json(conn, 200, s);
  free(s);
  cJSON_Delete(root);
  return ret;
}

enum MHD_Result http_send_flat(struct MHD_Connection *conn, const char *lang, const char *fields_json_object) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "code", 200);
  cJSON_AddStringToObject(root, "msg", i18n_t(lang, "common.success"));
  obs_set_body(200, i18n_t(lang, "common.success"));
  // 把 fields 对象的每个键平铺进 root
  cJSON *fields = fields_json_object ? cJSON_Parse(fields_json_object) : NULL;
  if (fields) {
    cJSON *item = NULL;
    cJSON_ArrayForEach(item, fields) {
      cJSON_AddItemToObject(root, item->string, cJSON_Duplicate(item, 1));
    }
    cJSON_Delete(fields);
  }
  char *s = cJSON_PrintUnformatted(root);
  enum MHD_Result ret = http_send_json(conn, 200, s);
  free(s);
  cJSON_Delete(root);
  return ret;
}

// 把信封 code 映射成真实 HTTP 状态：401/500→HTTP200，403/400/404→HTTP=code（对齐 ApiException + filter + Nest 路由 404）
static int body_code_to_http(int body_code) {
  if (body_code == 403 || body_code == 400 || body_code == 404) return body_code;
  return 200;
}

enum MHD_Result http_send_biz_error(struct MHD_Connection *conn, const char *lang, const char *err_code) {
  const biz_error_def_t *def = i18n_find_error(err_code);
  // status 0 → body code 500；401/403/400 直用
  int body_code = (def && def->status) ? def->status : 500;
  const char *msg = def ? i18n_t(lang, def->catalog_key) : i18n_t(lang, "common.fail");

  // 权限守卫拒绝（RBAC/角色不足、超管账号保护）走 HTTP 200 + body code 403，对齐 Go response.Forbidden
  // 与 NestJS guard 抛普通 ApiException(HTTP 200) 同口径；仅 tenant 等显式 403（catalog 其它 403 码）保留真实 HTTP 403
  int http_status = (strcmp(err_code, "FORBIDDEN") == 0) ? 200 : body_code_to_http(body_code);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "code", body_code);
  cJSON_AddStringToObject(root, "msg", msg);
  cJSON_AddStringToObject(root, "errCode", err_code);
  obs_set_body(body_code, msg);
  char *s = cJSON_PrintUnformatted(root);
  enum MHD_Result ret = http_send_json(conn, http_status, s);
  free(s);
  cJSON_Delete(root);
  return ret;
}

enum MHD_Result http_send_error(struct MHD_Connection *conn, const char *lang, int code, const char *msg) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "code", code);
  cJSON_AddStringToObject(root, "msg", msg ? msg : i18n_t(lang, "common.fail"));
  obs_set_body(code, msg ? msg : i18n_t(lang, "common.fail"));
  char *s = cJSON_PrintUnformatted(root);
  enum MHD_Result ret = http_send_json(conn, body_code_to_http(code), s);
  free(s);
  cJSON_Delete(root);
  return ret;
}

enum MHD_Result http_send_error_status(struct MHD_Connection *conn, int http_status, int code, const char *msg) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "code", code);
  cJSON_AddStringToObject(root, "msg", msg ? msg : "");
  obs_set_body(code, msg ? msg : "");
  char *s = cJSON_PrintUnformatted(root);
  enum MHD_Result ret = http_send_json(conn, http_status, s);
  free(s);
  cJSON_Delete(root);
  return ret;
}

int http_parse_id_list(const char *s, long *out, int max) {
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

// 个人 UI 偏好端点（sys_ui_pref 单表，分页挡位记忆）
// 逐字对齐 NestJS sys_user.controller.ts 的 pref/pagination 两端点 + sys_ui_pref.service.ts
// 路径在 /system/user/pref/pagination，仅需登录（无权限串）；必须先于 register_user_routes 分发
#include "handlers.h"
#include "modules/system/db_uipref.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdlib.h>
#include <string.h>

// 解析 config 表的分页挡位 JSON 数组（pagination_page_sizes_admin）
// DB 配置值是系统边界：解析失败/格式非法返回 NULL（cJSON null），由前端用默认挡位兜底
// 对齐 NestJS parsePageSizes：必须是非空数组且每项为正整数
static cJSON *parse_page_sizes(const char *config_value) {
  if (!config_value) return cJSON_CreateNull();
  cJSON *parsed = cJSON_Parse(config_value);
  if (!cJSON_IsArray(parsed) || cJSON_GetArraySize(parsed) == 0) {
    cJSON_Delete(parsed);
    return cJSON_CreateNull();
  }
  cJSON *item = NULL;
  cJSON_ArrayForEach(item, parsed) {
    // 整数且 > 0，否则非法
    if (!cJSON_IsNumber(item) || item->valuedouble <= 0 || item->valuedouble != (double)(long)item->valuedouble) {
      cJSON_Delete(parsed);
      return cJSON_CreateNull();
    }
  }
  return parsed;
}

// GET /system/user/pref/pagination —— 挡位配置 + 各位置 pageSize 偏好
static enum MHD_Result h_get_pagination(struct MHD_Connection *conn, http_ctx_t *ctx) {
  char *config_value = db_config_value("pagination_page_sizes_admin");
  char *pagination = db_uipref_get_pagination(ctx->auth_user_id);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "pageSizes", parse_page_sizes(config_value));
  cJSON *pag = cJSON_Parse(pagination);
  cJSON_AddItemToObject(data, "pagination", cJSON_IsObject(pag) ? pag : cJSON_CreateObject());

  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, djson);
  free(djson);
  cJSON_Delete(data);
  free(config_value);
  free(pagination);
  return ret;
}

// PUT /system/user/pref/pagination —— 保存某位置选择的 pageSize
static enum MHD_Result h_put_pagination(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  cJSON *key_item = body ? cJSON_GetObjectItem(body, "key") : NULL;
  cJSON *size_item = body ? cJSON_GetObjectItem(body, "size") : NULL;

  // 校验：key 非空字符串(<=100)，size 1..1000 整数（对齐 ReqUpdatePaginationPrefDto）
  if (!cJSON_IsString(key_item) || !key_item->valuestring || !key_item->valuestring[0] ||
      strlen(key_item->valuestring) > 100 || !cJSON_IsNumber(size_item)) {
    cJSON_Delete(body);
    return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }
  if (size_item->valuedouble != (double)(long)size_item->valuedouble) {
    cJSON_Delete(body);
    return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }
  long size = (long)size_item->valuedouble;
  if (size < 1 || size > 1000) {
    cJSON_Delete(body);
    return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }

  db_uipref_set_pagination(ctx->auth_user_id, key_item->valuestring, size);
  cJSON_Delete(body);
  // 无返回体，信封 { code:200, msg }
  return http_send_ok(conn, lang, NULL);
}

// 主 router 调用：命中 /system/user/pref/pagination 则置 *matched=true 跑 JWT 守卫 + 分发
// 否则置 *matched=false 让 router 继续（注意：必须先于 register_user_routes 分发，二者共用 /system/user 前缀）
enum MHD_Result register_ui_pref_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *path = ctx->path;
  const char *method = ctx->method;
  *matched = false;
  if (strcmp(path, "/system/user/pref/pagination") != 0) return MHD_NO;
  *matched = true;

  const char *lang = ctx->accept_language;
  // 仅需登录：先跑 JWT 守卫注入 auth_user_id
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  if (strcmp(method, "GET") == 0) return h_get_pagination(conn, ctx);
  if (strcmp(method, "PUT") == 0) return h_put_pagination(conn, ctx);
  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

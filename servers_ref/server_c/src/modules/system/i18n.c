// 国际化端点（公开，前端 i18n 拉取）
// 逐字对齐 NestJS sys_i18n.controller.ts：langs / catalog/:lang / t
// 三端点 @Public()，无需 JWT 守卫；返回值经信封包进 data
#include "handlers.h"
#include "common/i18n_catalog.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdlib.h>
#include <string.h>

// GET /system/i18n/langs —— 支持的语言列表
static enum MHD_Result h_langs(struct MHD_Connection *conn, http_ctx_t *ctx) {
  char *langs = i18n_supported_langs_json();
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, langs);
  free(langs);
  return ret;
}

// GET /system/i18n/catalog/:lang —— 某语言完整文案包
static enum MHD_Result h_catalog(struct MHD_Connection *conn, http_ctx_t *ctx, const char *lang) {
  char *cat = i18n_catalog_json(lang);
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, cat);
  free(cat);
  return ret;
}

// GET /system/i18n/t?key=xxx —— 翻译指定 key（按 Accept-Language）
static enum MHD_Result h_translate(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *key = MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, "key");
  const char *lang = i18n_negotiate(ctx->accept_language);
  const char *text = i18n_t(lang, key ? key : "");
  // 返回值是字符串，包成 JSON 字符串作为 data
  cJSON *s = cJSON_CreateString(text);
  char *djson = cJSON_PrintUnformatted(s);
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, djson);
  free(djson);
  cJSON_Delete(s);
  return ret;
}

enum MHD_Result register_i18n_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *path = ctx->path;
  const char *method = ctx->method;
  *matched = false;
  if (strncmp(path, "/system/i18n", 12) != 0) return MHD_NO;
  if (path[12] != '\0' && path[12] != '/') return MHD_NO;
  *matched = true;

  // 三端点公开，无 JWT 守卫
  if (strcmp(method, "GET") == 0 && strcmp(path, "/system/i18n/langs") == 0) return h_langs(conn, ctx);
  if (strcmp(method, "GET") == 0 && strcmp(path, "/system/i18n/t") == 0) return h_translate(conn, ctx);
  // GET /system/i18n/catalog/:lang
  if (strcmp(method, "GET") == 0 && strncmp(path, "/system/i18n/catalog/", 21) == 0)
    return h_catalog(conn, ctx, path + 21);

  return http_send_biz_error(conn, ctx->accept_language, "NOT_FOUND");
}

// 字典管理 sys_dict_type / sys_dict_data 端点（CRUD + 缓存读穿透 + SCAN 刷新）
// 路径/字段/权限串逐字对齐 NestJS sys_dict.controller.ts + sys_dict.service.ts
// 缓存：getDictDataByDictType 读穿透回填 qadmin:sys:dict:{dictType}；refreshCache 用 SCAN 清 dictPattern
// 对齐 NestJS：字典 CRUD 不单独失效缓存/不广播（仅 refreshCache 清理），见 knownGaps
//
// 路由接入：导出 register_dict_routes(conn, ctx, &matched)，匹配 /system/dict* 则内部跑 auth_guard + 守卫
#include "handlers.h"
#include "common/authz.h"
#include "modules/system/db_config.h"
#include "modules/monitor/db_monlog.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/time_util.h"
#include "common/env.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdlib.h>
#include <string.h>

static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

static const char *body_str(cJSON *b, const char *k, const char *def) {
  cJSON *v = b ? cJSON_GetObjectItem(b, k) : NULL;
  return cJSON_IsString(v) ? v->valuestring : def;
}

static long body_long(cJSON *b, const char *k, long def) {
  cJSON *v = b ? cJSON_GetObjectItem(b, k) : NULL;
  if (cJSON_IsNumber(v)) return (long)v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring[0]) return atol(v->valuestring);
  return def;
}

static long path_tail_id(const char *path, const char *prefix) {
  size_t plen = strlen(prefix);
  if (strncmp(path, prefix, plen) != 0) return 0;
  return atol(path + plen);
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

// ===== 字典类型 =====

// POST/PUT /system/dict/type
static enum MHD_Result do_type_add_or_update(struct MHD_Connection *conn, http_ctx_t *ctx, bool is_update) {
  const char *lang = ctx->accept_language;
  const char *perm = is_update ? "system:dict:edit" : "system:dict:add";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  long dict_id = is_update ? body_long(body, "dictId", 0) : 0;
  const char *dict_name = body_str(body, "dictName", "");
  const char *dict_type = body_str(body, "dictType", "");
  if (!dict_name[0] || !dict_type[0] || strlen(dict_type) > 100) {
    cJSON_Delete(body);
    return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }
  // 字典类型排重（编辑排除自身）
  if (db_dict_type_exists(dict_type, dict_id)) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "该字典类型已存在，请更换");
  }
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_dict_type_add_or_update(
    dict_id, dict_name, dict_type,
    body_str(body, "status", "0"), body_str(body, "remark", ""), user_name, is_update);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // @Log 操作审计（新增=2 / 修改=3）
  db_oper_log_insert("字典管理", is_update ? "3" : "2",
                     is_update ? "SysDictType.update()" : "SysDictType.add()",
                     ctx->method, user_name, "", ctx->path, ctx->client_ip, ctx->body, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// GET /system/dict/type/list
static enum MHD_Result do_type_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dict:query";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  const char *page_num_s = q(conn, "pageNum");
  const char *page_size_s = q(conn, "pageSize");
  int page_num = page_num_s ? atoi(page_num_s) : 1;
  int page_size = page_size_s ? atoi(page_size_s) : 10;
  // 业务时区日期范围串 → UTC（DB 存 UTC，禁止业务时区裸串直接比较），转换失败/空则不加该条件
  const char *begin_in = q(conn, "params[beginTime]");
  const char *end_in = q(conn, "params[endTime]");
  char lo[20], hi[20];
  const char *begin_use = (begin_in && biz_begin_to_utc(begin_in, g_env.biz_timezone, lo, sizeof(lo))) ? lo : NULL;
  const char *end_use = (end_in && biz_end_inclusive_to_utc(end_in, g_env.biz_timezone, hi, sizeof(hi))) ? hi : NULL;
  char *data = db_dict_type_list_json(
    q(conn, "dictName"), q(conn, "dictType"), q(conn, "status"),
    begin_use, end_use, page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /system/dict/type/optionselect（全部类型，无分页）
static enum MHD_Result do_type_optionselect(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dict:query";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  char *data = db_dict_type_all_json();
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /system/dict/type/:typeId
static enum MHD_Result do_type_one(struct MHD_Connection *conn, http_ctx_t *ctx, long type_id) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dict:query";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  char *data = db_dict_type_one_json(type_id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// DELETE /system/dict/type/refreshCache（SCAN 清全部字典缓存）
static enum MHD_Result do_refresh_cache(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dict:remove";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  redis_scan_del(RK_SYS_DICT_PATTERN);
  return http_send_ok(conn, lang, NULL);
}

// DELETE /system/dict/type/:typeIds（逗号串；类型下有数据则拒绝）
static enum MHD_Result do_type_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dict:remove";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  long ids[256];
  int count = parse_id_list(ids_str, ids, 256);
  db_result_t r = db_dict_type_delete(ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  // @Log 操作审计（删除=4），param 取 path 中的 ids 串
  db_oper_log_insert("字典管理", "4", "SysDictType.delete()",
                     ctx->method, user_name, "", ctx->path, ctx->client_ip, ids_str, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// ===== 字典数据 =====

// GET /system/dict/data/type/:dictType（字典项渲染，仅登录，不挂细粒度权限；读穿透回填）
static enum MHD_Result do_data_by_type(struct MHD_Connection *conn, http_ctx_t *ctx, const char *dict_type) {
  const char *lang = ctx->accept_language;
  // 读穿透：命中缓存直接返回（缓存值是字典数据数组 JSON 串）
  char keybuf[256];
  rk_sys_dict(keybuf, sizeof(keybuf), dict_type);
  char *cached = redis_get(keybuf);
  if (cached) {
    enum MHD_Result ret = http_send_ok(conn, lang, cached);
    free(cached);
    return ret;
  }
  char *data = db_dict_data_by_type_json(dict_type);
  // 对齐 NestJS：字典数据缓存永久无过期（手动 refreshCache 清理），ttl<=0 表示不设过期
  redis_set_ex(keybuf, data, 0);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /system/dict/data/list
static enum MHD_Result do_data_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dict:query";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  const char *dict_type = q(conn, "dictType");
  if (!dict_type || !dict_type[0]) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *page_num_s = q(conn, "pageNum");
  const char *page_size_s = q(conn, "pageSize");
  int page_num = page_num_s ? atoi(page_num_s) : 1;
  int page_size = page_size_s ? atoi(page_size_s) : 10;
  char *data = db_dict_data_list_json(
    dict_type, q(conn, "dictLabel"), q(conn, "status"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// POST /system/dict/data
static enum MHD_Result do_data_add(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dict:add";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *dict_type = body_str(body, "dictType", "");
  const char *dict_value = body_str(body, "dictValue", "");
  if (!dict_type[0]) {
    cJSON_Delete(body);
    return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }
  // 键值排重（controller 先查，service 再查；此处对齐 controller 的前置校验）
  if (db_dict_data_value_exists(dict_type, dict_value, 0)) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "该数据键值已存在，请更换");
  }
  // 字典类型存在性校验（对齐 service addOrUpdateDictData）
  if (!db_dict_type_name_exists(dict_type)) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "字典类型不存在");
  }
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_dict_data_add_or_update(
    0, dict_type, body_long(body, "dictSort", 0),
    body_str(body, "dictLabel", ""), dict_value,
    body_str(body, "cssClass", ""), body_str(body, "listClass", ""),
    body_str(body, "isDefault", "N"), body_str(body, "status", "0"),
    body_str(body, "remark", ""), user_name, false);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // @Log 操作审计（新增=2）
  db_oper_log_insert("字典数据", "2", "SysDictData.add()",
                     ctx->method, user_name, "", ctx->path, ctx->client_ip, ctx->body, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// PUT /system/dict/data
static enum MHD_Result do_data_update(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dict:edit";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long dict_code = body_long(body, "dictCode", 0);
  const char *dict_type = body_str(body, "dictType", "");
  const char *dict_value = body_str(body, "dictValue", "");
  if (dict_code <= 0 || !dict_type[0]) {
    cJSON_Delete(body);
    return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }
  // 键值排重（编辑排除自身，对齐 service getDictDataByTypeOrValue with dictCode）
  if (db_dict_data_value_exists(dict_type, dict_value, dict_code)) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "该数据键值已存在，请更换");
  }
  if (!db_dict_type_name_exists(dict_type)) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "字典类型不存在");
  }
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_dict_data_add_or_update(
    dict_code, dict_type, body_long(body, "dictSort", 0),
    body_str(body, "dictLabel", ""), dict_value,
    body_str(body, "cssClass", ""), body_str(body, "listClass", ""),
    body_str(body, "isDefault", "N"), body_str(body, "status", "0"),
    body_str(body, "remark", ""), user_name, true);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // @Log 操作审计（修改=3）
  db_oper_log_insert("字典数据", "3", "SysDictData.update()",
                     ctx->method, user_name, "", ctx->path, ctx->client_ip, ctx->body, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// GET /system/dict/data/:dictCode
static enum MHD_Result do_data_one(struct MHD_Connection *conn, http_ctx_t *ctx, long dict_code) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dict:query";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  char *data = db_dict_data_one_json(dict_code);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// DELETE /system/dict/data/:dictDatas（逗号串）
static enum MHD_Result do_data_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:dict:remove";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  long codes[256];
  int count = parse_id_list(ids_str, codes, 256);
  db_result_t r = db_dict_data_delete(codes, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  // @Log 操作审计（删除=4），param 取 path 中的 ids 串
  db_oper_log_insert("字典数据", "4", "SysDictData.delete()",
                     ctx->method, user_name, "", ctx->path, ctx->client_ip, ids_str, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// 路由分发：匹配 /system/dict* 则跑 auth_guard + 对应 handler，置 *matched=true 并返回响应
enum MHD_Result register_dict_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  int is_dict = strncmp(p, "/system/dict/", 13) == 0;
  if (!is_dict) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 所有 dict 端点均需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  // ----- 字典类型 -----
  if (strcmp(p, "/system/dict/type") == 0) {
    if (strcmp(m, "POST") == 0) return do_type_add_or_update(conn, ctx, false);
    if (strcmp(m, "PUT") == 0) return do_type_add_or_update(conn, ctx, true);
  }
  if (strcmp(m, "GET") == 0) {
    if (strcmp(p, "/system/dict/type/list") == 0) return do_type_list(conn, ctx);
    if (strcmp(p, "/system/dict/type/optionselect") == 0) return do_type_optionselect(conn, ctx);
    if (strncmp(p, "/system/dict/data/type/", 23) == 0) return do_data_by_type(conn, ctx, p + 23);
    if (strcmp(p, "/system/dict/data/list") == 0) return do_data_list(conn, ctx);
    if (strncmp(p, "/system/dict/type/", 18) == 0) {
      return do_type_one(conn, ctx, path_tail_id(p, "/system/dict/type/"));
    }
    if (strncmp(p, "/system/dict/data/", 18) == 0) {
      return do_data_one(conn, ctx, path_tail_id(p, "/system/dict/data/"));
    }
  }
  if (strcmp(p, "/system/dict/data") == 0) {
    if (strcmp(m, "POST") == 0) return do_data_add(conn, ctx);
    if (strcmp(m, "PUT") == 0) return do_data_update(conn, ctx);
  }
  if (strcmp(m, "DELETE") == 0) {
    if (strcmp(p, "/system/dict/type/refreshCache") == 0) return do_refresh_cache(conn, ctx);
    if (strncmp(p, "/system/dict/type/", 18) == 0) return do_type_delete(conn, ctx, p + 18);
    if (strncmp(p, "/system/dict/data/", 18) == 0) return do_data_delete(conn, ctx, p + 18);
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

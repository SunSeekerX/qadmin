// 参数配置 sys_config 管理端点（CRUD + 缓存读穿透 + 失效广播）
// 路径/字段/权限串逐字对齐 NestJS sys_config.controller.ts + sys_config.service.ts
// 鉴权：每个端点入口 authz_require(权限串)；写操作后 del 配置缓存 + INCR version + PUBLISH refresh
//
// 路由接入：本文件导出 register_config_routes(conn, ctx, &matched)，匹配 /system/config* 则内部跑
// auth_guard(JWT 守卫) + 权限串守卫并返回响应、置 *matched=true；主控在 router.c 统一调用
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

// 取查询参数（缺失返回 NULL）
static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// body JSON 取字符串字段（缺失/null → def）
static const char *body_str(cJSON *b, const char *k, const char *def) {
  cJSON *v = b ? cJSON_GetObjectItem(b, k) : NULL;
  return cJSON_IsString(v) ? v->valuestring : def;
}

// body JSON 取整数（缺失/null → def）
static long body_long(cJSON *b, const char *k, long def) {
  cJSON *v = b ? cJSON_GetObjectItem(b, k) : NULL;
  if (cJSON_IsNumber(v)) return (long)v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring[0]) return atol(v->valuestring);
  return def;
}

// 取 path 中 prefix 之后的整数
static long path_tail_id(const char *path, const char *prefix) {
  size_t plen = strlen(prefix);
  if (strncmp(path, prefix, plen) != 0) return 0;
  return atol(path + plen);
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

// 删配置缓存键（单个 configKey），key 空串跳过
static void del_config_cache(const char *config_key) {
  if (!config_key || !config_key[0]) return;
  char buf[256];
  redis_del(rk_sys_config(buf, sizeof(buf), config_key));
}

// 配置变更广播：INCR qadmin:config:version → PUBLISH qadmin:config:refresh <version>
static void broadcast_config_change(void) {
  long version = redis_incr(RK_CONFIG_VERSION);
  char vbuf[32];
  snprintf(vbuf, sizeof(vbuf), "%ld", version);
  redis_publish(RK_CONFIG_REFRESH_CHANNEL, vbuf);
}

// 新增/编辑公共体（addOrUpdate）：键值排重 → 落库 → del 旧/新键缓存 → 广播
static enum MHD_Result do_add_or_update(struct MHD_Connection *conn, http_ctx_t *ctx, bool is_update) {
  const char *lang = ctx->accept_language;
  const char *perm = is_update ? "system:config:edit" : "system:config:add";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  long config_id = is_update ? body_long(body, "configId", 0) : 0;
  // configKey 指向 body cJSON 树内部，下面 cJSON_Delete(body) 后还要用，先拷出来
  char config_key[128];
  snprintf(config_key, sizeof(config_key), "%s", body_str(body, "configKey", ""));
  const char *config_name = body_str(body, "configName", "");
  const char *config_type = body_str(body, "configType", "N");
  const char *config_value = body_str(body, "configValue", "");
  // 字段长度上限对齐 NestJS DTO：configKey<=100 / configValue<=500
  if (!config_name[0] || !config_key[0] || (strcmp(config_type, "Y") != 0 && strcmp(config_type, "N") != 0)
      || strlen(config_key) > 100 || strlen(config_value) > 500) {
    cJSON_Delete(body);
    return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }
  // 键值排重（编辑排除自身）
  if (db_config_key_exists(config_key, config_id)) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "参数键值已存在，请更换");
  }

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  char old_key[128] = "";
  db_result_t r = db_config_add_or_update(
    config_id, config_name, config_key,
    body_str(body, "configValue", ""), config_type,
    body_str(body, "remark", ""), user_name, is_update, old_key, sizeof(old_key));
  cJSON_Delete(body);

  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // 旧键名变更时失效旧键，再失效新键，最后广播
  if (old_key[0] && strcmp(old_key, config_key) != 0) del_config_cache(old_key);
  del_config_cache(config_key);
  broadcast_config_change();
  // @Log 操作审计（新增=2/修改=3）
  db_oper_log_insert("参数设置", is_update ? "3" : "2", is_update ? "SysConfig.update()" : "SysConfig.add()",
                     ctx->method, user_name, "", ctx->path, ctx->client_ip, ctx->body, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// GET /system/config/list
static enum MHD_Result do_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:config:query";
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
  char *data = db_config_list_json(
    q(conn, "configName"), q(conn, "configKey"), q(conn, "configType"),
    begin_use, end_use, page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /system/config/configKey/:configKey（缓存读穿透回填）
static enum MHD_Result do_one_by_key(struct MHD_Connection *conn, http_ctx_t *ctx, const char *config_key) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:config:query";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);

  // 读穿透：GET 缓存命中返回；未命中查 DB 回填 SET（对齐 lazyFindByConfigKey）
  // 返回值是「字符串」，按 JSON 字符串序列化进信封 data
  char keybuf[256];
  rk_sys_config(keybuf, sizeof(keybuf), config_key);
  char *cached = redis_get(keybuf);
  if (cached) {
    cJSON *s = cJSON_CreateString(cached);
    char *js = cJSON_PrintUnformatted(s);
    free(cached);
    cJSON_Delete(s);
    enum MHD_Result ret = http_send_ok(conn, lang, js);
    free(js);
    return ret;
  }
  char value[1024];
  db_config_value_by_key(config_key, value, sizeof(value));
  // 永久键（对齐 NestJS lazyFindByConfigKey 的 redis.set 无 TTL），ttl<=0 不设过期
  redis_set_ex(keybuf, value, 0);
  cJSON *s = cJSON_CreateString(value);
  char *js = cJSON_PrintUnformatted(s);
  cJSON_Delete(s);
  enum MHD_Result ret = http_send_ok(conn, lang, js);
  free(js);
  return ret;
}

// GET /system/config/:configId
static enum MHD_Result do_one(struct MHD_Connection *conn, http_ctx_t *ctx, long config_id) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:config:query";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  char *data = db_config_one_json(config_id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// DELETE /system/config/refreshCache（SCAN 清全部配置缓存）
static enum MHD_Result do_refresh_cache(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:config:remove";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);
  redis_scan_del(RK_SYS_CONFIG_PATTERN);
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  // @Log 操作审计（清空缓存=9）
  db_oper_log_insert("参数设置", "9", "SysConfig.refreshCache()",
                     ctx->method, user_name, "", ctx->path, ctx->client_ip, "", 0, "");
  return http_send_ok(conn, lang, NULL);
}

// DELETE /system/config/:configIds（逗号串，删后失效命中键 + 广播）
static enum MHD_Result do_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:config:remove";
  const char *errc = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (errc) return http_send_biz_error(conn, lang, errc);

  long ids[256];
  int count = parse_id_list(ids_str, ids, 256);
  char keys[256][128];
  int nkeys = db_config_delete(ids, count, keys, 256);
  for (int i = 0; i < nkeys; i++) del_config_cache(keys[i]);
  broadcast_config_change();
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  // @Log 操作审计（删除=4），param 取 path 中的 ids 串
  db_oper_log_insert("参数设置", "4", "SysConfig.delete()",
                     ctx->method, user_name, "", ctx->path, ctx->client_ip, ids_str, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// 路由分发：匹配 /system/config* 则跑 auth_guard + 对应 handler，置 *matched=true 并返回响应
enum MHD_Result register_config_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  int is_config = strcmp(p, "/system/config") == 0 || strncmp(p, "/system/config/", 15) == 0;
  if (!is_config) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 所有 config 端点均需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  if (strcmp(m, "POST") == 0 && strcmp(p, "/system/config") == 0) return do_add_or_update(conn, ctx, false);
  if (strcmp(m, "PUT") == 0 && strcmp(p, "/system/config") == 0) return do_add_or_update(conn, ctx, true);

  if (strcmp(m, "GET") == 0) {
    if (strcmp(p, "/system/config/list") == 0) return do_list(conn, ctx);
    if (strncmp(p, "/system/config/configKey/", 25) == 0) {
      return do_one_by_key(conn, ctx, p + 25);
    }
    long id = path_tail_id(p, "/system/config/");
    if (id > 0) return do_one(conn, ctx, id);
  }

  if (strcmp(m, "DELETE") == 0) {
    if (strcmp(p, "/system/config/refreshCache") == 0) return do_refresh_cache(conn, ctx);
    if (strncmp(p, "/system/config/", 15) == 0 && p[15]) return do_delete(conn, ctx, p + 15);
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

// 导航管理端点（nav）。逐字对齐 NestJS NavController（路由前缀 /nav）
// /nav/data 公开（无 JWT 守卫）；其余端点需登录，写操作判 biz:nav:add/edit/remove 权限串
// 读端点（categories/websites 查询）仅需登录无权限串（对齐 NestJS：仅 @ApiBearerAuth 无 @RequiresPermissions）
// 路由经 register_nav_routes 统一接入 router.c
// 注意：check-url 无法真实探测（server_c 无对外 HTTP 客户端），仅做 SSRF 黑名单 + URL 校验，见 knownGaps
#include "handlers.h"
#include "common/authz.h"
#include "modules_biz/nav/db_nav.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// 与 db_nav.c 约定的「记录不存在」哨兵：db_result_t.affected 为此值时返 NOT_FOUND(404) 对齐 NestJS
#define NAV_NOT_FOUND (-404L)

// 写操作失败统一应答：命中不存在 → NOT_FOUND(404)；其它 → 500
static enum MHD_Result nav_fail(struct MHD_Connection *conn, const char *lang, db_result_t r) {
  if (r.affected == NAV_NOT_FOUND) return http_send_biz_error(conn, lang, "NOT_FOUND");
  return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
}


// 取查询参数（缺失返回 NULL）
static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// 取 body 字符串字段（缺失返回 NULL）
static const char *json_str(cJSON *body, const char *key) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : NULL;
}

// 取 body 数字字段到 *out，存在且为数字/数字串返回 true
static bool json_num(cJSON *body, const char *key, long *out) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  if (cJSON_IsNumber(it)) { *out = (long)it->valuedouble; return true; }
  if (cJSON_IsString(it) && it->valuestring[0]) { *out = atol(it->valuestring); return true; }
  return false;
}

// ===== 校验辅助（对齐 nav.dto.ts class-validator 约束）=====
// 字段存在但非数字（含非纯数字串）→ 视为类型错误（对齐 @IsNumber，NestJS 不做 string→number 隐式转换）
static bool field_is_bad_number(cJSON *body, const char *key) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  if (!it || cJSON_IsNull(it)) return false;  // 缺失/null 交给 @IsOptional / @IsNotEmpty 单独判
  return !cJSON_IsNumber(it);                 // 存在但不是 JSON number → 非法（"abc"/数组/对象）
}

// UTF-8 字符数（非字节数，对齐 class-validator @Length 按码点计）
static int utf8_len(const char *s) {
  int n = 0;
  for (const unsigned char *p = (const unsigned char *)s; *p; p++)
    if ((*p & 0xC0) != 0x80) n++;
  return n;
}

// 颜色代码校验：必须 ^#[0-9A-Fa-f]{6}$（对齐 @Length(7,7) + @Matches）
static bool color_valid(const char *c) {
  if (!c || strlen(c) != 7 || c[0] != '#') return false;
  for (int i = 1; i < 7; i++) if (!isxdigit((unsigned char)c[i])) return false;
  return true;
}

// 解析逗号分隔/JSON 数组 id 串到 out（最多 max），返回数量。body 可能是 "[1,2,3]" 或 "1,2,3"
static int parse_ids(const char *s, long *out, int max) {
  int n = 0;
  if (!s) return 0;
  const char *p = s;
  while (*p && n < max) {
    while (*p && !isdigit((unsigned char)*p) && *p != '-') p++;
    if (!*p) break;
    char *end;
    long v = strtol(p, &end, 10);
    if (end == p) break;
    out[n++] = v;
    p = end;
  }
  return n;
}

// 切分 rest（形如 "/a/b/c"）为段，写入 segs[max][64]，返回段数
static int split_segs(const char *rest, char segs[][64], int max) {
  int n = 0;
  const char *p = rest;
  if (*p == '/') p++;
  while (*p && n < max) {
    const char *start = p;
    while (*p && *p != '/') p++;
    int len = (int)(p - start);
    if (len >= 64) len = 63;
    memcpy(segs[n], start, len);
    segs[n][len] = '\0';
    n++;
    if (*p == '/') p++;
  }
  return n;
}

// SSRF 字面量黑名单（对齐 NestJS isBlockedSsrfHost）：localhost/内网/云元数据
static bool is_blocked_ssrf_host(const char *host_in) {
  char host[256];
  // 小写 + 去 IPv6 方括号
  int j = 0;
  for (const char *p = host_in; *p && j < 255; p++) {
    if (*p == '[' || *p == ']') continue;
    host[j++] = (char)tolower((unsigned char)*p);
  }
  host[j] = '\0';
  if (strcmp(host, "localhost") == 0 || strcmp(host, "::1") == 0) return true;
  size_t hl = strlen(host);
  if (hl >= 6 && strcmp(host + hl - 6, ".local") == 0) return true;
  if (hl >= 9 && strcmp(host + hl - 9, ".internal") == 0) return true;
  int a, b, c, d;
  if (sscanf(host, "%d.%d.%d.%d", &a, &b, &c, &d) != 4) return false;
  if (a == 0 || a == 127 || a == 10) return true;
  if (a == 172 && b >= 16 && b <= 31) return true;
  if (a == 192 && b == 168) return true;
  if (a == 169 && b == 254) return true;
  return false;
}

// 从 url 抽 host（http(s):// 之后到 / 或 : 之前）到 out。失败返回 false
static bool extract_host(const char *url, char *out, int size) {
  const char *p = NULL;
  if (strncmp(url, "http://", 7) == 0) p = url + 7;
  else if (strncmp(url, "https://", 8) == 0) p = url + 8;
  else return false;
  int n = 0;
  while (*p && *p != '/' && *p != ':' && *p != '?' && *p != '#' && n < size - 1) out[n++] = *p++;
  out[n] = '\0';
  return n > 0;
}

// ========== 公开：前端展示数据 ==========

static enum MHD_Result do_nav_data(struct MHD_Connection *conn, http_ctx_t *ctx) {
  char *data = db_nav_full_data_json();
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

// ========== 分类 ==========

static enum MHD_Result do_category_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_nav_category_list_json(page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

static enum MHD_Result do_category_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  char *data = db_nav_category_one_json(id);
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

static enum MHD_Result do_category_create(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:nav:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *name = json_str(body, "name");
  // name @IsNotEmpty @Length(2,50)；sort @IsNumber @IsOptional
  if (!name || utf8_len(name) < 2 || utf8_len(name) > 50 || field_is_bad_number(body, "sort")) {
    cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }
  long sort; bool has_sort = json_num(body, "sort", &sort);
  char user_name[64]; authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_nav_category_create(name, has_sort ? &sort : NULL, json_str(body, "remark"), user_name);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  char *data = db_nav_category_one_json(r.affected);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result do_category_update(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:nav:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  // UpdateCategoryDto: name @IsOptional @Length(2,50)；sort @IsOptional @IsNumber
  const char *upd_name = json_str(body, "name");
  if ((upd_name && (utf8_len(upd_name) < 2 || utf8_len(upd_name) > 50)) || field_is_bad_number(body, "sort")) {
    cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }
  long sort; bool has_sort = json_num(body, "sort", &sort);
  char user_name[64]; authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_nav_category_update(id, json_str(body, "name"), has_sort ? &sort : NULL,
                                         json_str(body, "remark"), user_name);
  cJSON_Delete(body);
  if (!r.ok) return nav_fail(conn, lang, r);
  char *data = db_nav_category_one_json(id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result do_category_delete(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:nav:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  db_result_t r = db_nav_category_delete(id);
  if (!r.ok) return nav_fail(conn, lang, r);
  return http_send_ok(conn, lang, "{\"success\":true}");
}

static enum MHD_Result do_category_delete_many(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:nav:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  long ids[256];
  int count = parse_ids(ctx->body, ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_nav_category_delete_many(ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, "{\"success\":true}");
}

// ========== 网站 ==========

static enum MHD_Result do_website_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  char *data = db_nav_website_list_all_json();
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

static enum MHD_Result do_website_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  char *data = db_nav_website_one_json(id);
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

static enum MHD_Result do_website_by_category(struct MHD_Connection *conn, http_ctx_t *ctx, long category_id) {
  char *data = db_nav_website_by_category_json(category_id);
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

static enum MHD_Result do_website_by_category_paging(struct MHD_Connection *conn, http_ctx_t *ctx, long category_id) {
  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_nav_website_by_category_paging_json(category_id, page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

static enum MHD_Result do_website_create(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:nav:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *name = json_str(body, "name");
  const char *url = json_str(body, "url");
  const char *desc = json_str(body, "description");
  const char *color = json_str(body, "color");
  long category_id;
  // CreateWebsiteDto: name @IsNotEmpty @Length(2,100); url @IsNotEmpty @IsUrl; categoryId @IsNotEmpty @IsNumber
  //   color @IsOptional @Length(7,7)+@Matches; description @IsOptional @Length(2,200); sort @IsOptional @IsNumber
  bool bad = !name || utf8_len(name) < 2 || utf8_len(name) > 100
          || !url || !url[0]
          || field_is_bad_number(body, "categoryId") || !json_num(body, "categoryId", &category_id)
          || field_is_bad_number(body, "sort")
          || (color && !color_valid(color))
          || (desc && (utf8_len(desc) < 2 || utf8_len(desc) > 200));
  if (bad) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  long sort; bool has_sort = json_num(body, "sort", &sort);
  char user_name[64]; authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_nav_website_create(name, json_str(body, "description"), url,
                                        json_str(body, "color"), has_sort ? &sort : NULL,
                                        category_id, json_str(body, "remark"), user_name, NULL);
  cJSON_Delete(body);
  if (!r.ok) return nav_fail(conn, lang, r);
  char *data = db_nav_website_one_json(r.affected);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result do_website_update(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:nav:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long sort; bool has_sort = json_num(body, "sort", &sort);
  long category_id; bool has_cat = json_num(body, "categoryId", &category_id);
  char user_name[64]; authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_nav_website_update(id, json_str(body, "name"), json_str(body, "description"),
                                        json_str(body, "url"), json_str(body, "color"),
                                        has_sort ? &sort : NULL, has_cat ? &category_id : NULL,
                                        json_str(body, "remark"), user_name, NULL);
  cJSON_Delete(body);
  if (!r.ok) return nav_fail(conn, lang, r);
  char *data = db_nav_website_one_json(id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result do_website_delete(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:nav:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  db_result_t r = db_nav_website_delete(id);
  if (!r.ok) return nav_fail(conn, lang, r);
  return http_send_ok(conn, lang, "{\"success\":true}");
}

static enum MHD_Result do_website_delete_many(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:nav:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  long ids[256];
  int count = parse_ids(ctx->body, ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_nav_website_delete_many(ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, "{\"success\":true}");
}

// ========== 通用 ==========

// PUT /nav/:type/:id/sort（type=categories|websites）
static enum MHD_Result do_update_sort(struct MHD_Connection *conn, http_ctx_t *ctx, int is_website, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:nav:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long sort;
  if (!json_num(body, "sort", &sort)) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  cJSON_Delete(body);
  db_result_t r = db_nav_update_sort(is_website, id, sort);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, "{\"success\":true}");
}

// GET /nav/check-url?url=...（无对外 HTTP 客户端，仅 SSRF 黑名单 + URL 校验，见 knownGaps）
static enum MHD_Result do_check_url(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *url = q(conn, "url");
  bool ok = false;
  char host[256];
  if (url && extract_host(url, host, sizeof(host)) && !is_blocked_ssrf_host(host)) ok = true;
  return http_send_ok(conn, ctx->accept_language, ok ? "{\"success\":true}" : "{\"success\":false}");
}

// GET /nav/favicon?url=...
static enum MHD_Result do_favicon(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *url = q(conn, "url");
  char host[256];
  cJSON *s;
  if (url && extract_host(url, host, sizeof(host))) {
    char fav[384];
    snprintf(fav, sizeof(fav), "https://www.google.com/s2/favicons?domain=%s&sz=64", host);
    s = cJSON_CreateString(fav);
  } else {
    s = cJSON_CreateString("");
  }
  char *data = cJSON_PrintUnformatted(s);
  cJSON_Delete(s);
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

// ========== 路由分发 ==========
enum MHD_Result register_nav_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/nav";
  size_t blen = strlen(base);
  int is_nav = strcmp(p, base) == 0 || strncmp(p, "/nav/", 5) == 0;
  if (!is_nav) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;
  const char *rest = p + blen;  // "" | "/data" | "/categories..." | "/websites..." | ...

  // 公开端点：前端展示数据（无 JWT 守卫）
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/data") == 0) return do_nav_data(conn, ctx);

  // 其余端点需登录态：跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  // 通用：check-url / favicon
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/check-url") == 0) return do_check_url(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/favicon") == 0) return do_favicon(conn, ctx);

  char segs[4][64];
  int nseg = split_segs(rest, segs, 4);

  // /nav/categories ...
  if (nseg >= 1 && strcmp(segs[0], "categories") == 0) {
    if (nseg == 1) {
      if (strcmp(m, "GET") == 0) return do_category_list(conn, ctx);
      if (strcmp(m, "POST") == 0) return do_category_create(conn, ctx);
      if (strcmp(m, "DELETE") == 0) return do_category_delete_many(conn, ctx);
    } else if (nseg == 2) {
      long id = atol(segs[1]);
      if (strcmp(m, "GET") == 0) return do_category_one(conn, ctx, id);
      if (strcmp(m, "PUT") == 0) return do_category_update(conn, ctx, id);
      if (strcmp(m, "DELETE") == 0) return do_category_delete(conn, ctx, id);
    } else if (nseg == 3) {
      long id = atol(segs[1]);
      // /nav/categories/:id/websites | /nav/categories/:id/sort
      if (strcmp(segs[2], "websites") == 0 && strcmp(m, "GET") == 0) return do_website_by_category(conn, ctx, id);
      if (strcmp(segs[2], "sort") == 0 && strcmp(m, "PUT") == 0) return do_update_sort(conn, ctx, 0, id);
    } else if (nseg == 4) {
      long id = atol(segs[1]);
      // /nav/categories/:id/websites/paging
      if (strcmp(segs[2], "websites") == 0 && strcmp(segs[3], "paging") == 0 && strcmp(m, "GET") == 0)
        return do_website_by_category_paging(conn, ctx, id);
    }
  }

  // /nav/websites ...
  if (nseg >= 1 && strcmp(segs[0], "websites") == 0) {
    if (nseg == 1) {
      if (strcmp(m, "GET") == 0) return do_website_list(conn, ctx);
      if (strcmp(m, "POST") == 0) return do_website_create(conn, ctx);
      if (strcmp(m, "DELETE") == 0) return do_website_delete_many(conn, ctx);
    } else if (nseg == 2) {
      long id = atol(segs[1]);
      if (strcmp(m, "GET") == 0) return do_website_one(conn, ctx, id);
      if (strcmp(m, "PUT") == 0) return do_website_update(conn, ctx, id);
      if (strcmp(m, "DELETE") == 0) return do_website_delete(conn, ctx, id);
    } else if (nseg == 3) {
      // /nav/websites/:id/sort
      if (strcmp(segs[2], "sort") == 0 && strcmp(m, "PUT") == 0) return do_update_sort(conn, ctx, 1, atol(segs[1]));
    }
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

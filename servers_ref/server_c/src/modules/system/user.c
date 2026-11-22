// sys_user 用户管理 handler（RBAC CRUD）
// 逐字对齐 NestJS sys_user.controller.ts + sys_user.service.ts
// 路由经 register_user_routes 接入主 router；每个端点：auth_guard(JWT) 已在入口跑 → authz_require 判权限 → 调 db_user_*
#include "handlers.h"
#include "common/authz.h"
#include "common/db_rbac.h"
#include "modules/system/db_tenant.h"
#include "modules/monitor/db_monlog.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/env.h"
#include "common/time_util.h"
#include "common/log.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <bcrypt/bcrypt.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

// 超管账号固定 user_id=1，受保护：禁止停用/改角色/重置密码/删除
#define SUPER_ADMIN_USER_ID 1

// 取查询参数（GET argument），缺失返回 NULL
static const char *qp(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// 当前请求的租户过滤值：tenant_enable 关 → -1（不过滤）
static long tenant_of(http_ctx_t *ctx) {
  return g_env.tenant_enable ? ctx->auth_tenant_id : -1;
}

// 解析 body 取 string 字段（缺失/null 返回 def）
static const char *jstr(cJSON *body, const char *key, const char *def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : def;
}

// 解析 body 取 long（支持数字或数字字符串）
static long jnum(cJSON *body, const char *key, long def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  if (cJSON_IsNumber(it)) return (long)it->valuedouble;
  if (cJSON_IsString(it) && it->valuestring) return atol(it->valuestring);
  return def;
}

// 解析 body 取 long 数组（roleIds/postIds）写入 out，返回数量
static int jarr(cJSON *body, const char *key, long *out, int max) {
  cJSON *arr = cJSON_GetObjectItem(body, key);
  int n = 0;
  if (cJSON_IsArray(arr)) {
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, arr) {
      if (n >= max) break;
      if (cJSON_IsNumber(it)) out[n++] = (long)it->valuedouble;
      else if (cJSON_IsString(it) && it->valuestring) out[n++] = atol(it->valuestring);
    }
  }
  return n;
}

// 解析逗号分隔 id 串（"1,2,3"）写入 out，返回数量
static int parse_id_list(const char *s, long *out, int max) {
  int n = 0;
  if (!s) return 0;
  const char *p = s;
  while (*p && n < max) {
    while (*p == ',' || *p == ' ') p++;
    if (!*p) break;
    out[n++] = atol(p);
    while (*p && *p != ',') p++;
  }
  return n;
}

// bcrypt 加密（round 10，对齐 NestJS bcrypt.hashSync(pwd, 10)）。失败 out[0]=0
static void bcrypt_hash(const char *plain, char *out, int out_size) {
  char salt[64], hashed[64];
  out[0] = '\0';
  if (bcrypt_gensalt(10, salt) != 0) return;
  if (bcrypt_hashpw(plain ? plain : "", salt, hashed) != 0) return;
  snprintf(out, out_size, "%s", hashed);
}

// 角色变更后失效相关用户登录态（按角色集合反查用户 id）
static void clear_sessions_by_roles(const long *role_ids, int role_count) {
  long uids[512];
  int n = db_user_ids_by_roles(role_ids, role_count, uids, 512);
  for (int i = 0; i < n; i++) authz_clear_user_session_cache(uids[i]);
}

// ===== 头像上传 multipart 解析 + 落盘（对齐 common.c / file.c 自包含实现）=====

#define AVATAR_MAX_FILE_SIZE (20 * 1024 * 1024)

// 头像白名单（图片，对齐 NestJS uploadFileFilter 图片子集，拒 .svg 防 XSS）
static bool avatar_ext_allowed(const char *ext) {
  static const char *allow[] = { "jpg", "jpeg", "png", "gif", "webp", "bmp", "ico" };
  for (int i = 0; i < (int)(sizeof(allow) / sizeof(allow[0])); i++)
    if (strcmp(ext, allow[i]) == 0) return true;
  return false;
}

static void avatar_lower_ext(const char *filename, char *out, int size) {
  out[0] = '\0';
  const char *dot = strrchr(filename, '.');
  if (!dot || !dot[1]) return;
  int o = 0;
  for (const char *p = dot + 1; *p && o < size - 1; p++) out[o++] = (char)tolower((unsigned char)*p);
  out[o] = '\0';
}

static void avatar_gen_uuid(char *out, int size) {
  static const char *hex = "0123456789abcdef";
  int n = size - 1 < 32 ? size - 1 : 32;
  FILE *f = fopen("/dev/urandom", "rb");
  if (f) {
    for (int i = 0; i < n; i++) { int c = fgetc(f); out[i] = hex[(c < 0 ? 0 : c) & 0xF]; }
    fclose(f);
  } else {
    static int seeded = 0;
    if (!seeded) { srand((unsigned)(time(NULL) ^ (long)(size_t)&seeded)); seeded = 1; }
    for (int i = 0; i < n; i++) out[i] = hex[rand() & 0xF];
  }
  out[n] = '\0';
}

static void avatar_date_prefix(char *out, int size) {
  // 业务日界目录（对齐 NestJS DateTime.now().toFormat，按业务时区分桶，多后端一致）
  biz_now_strftime(g_env.biz_timezone, "%Y/%m/%d", out, size);
}

static void avatar_mkdir_p(const char *path) {
  char tmp[1024];
  snprintf(tmp, sizeof(tmp), "%s", path);
  for (char *p = tmp + 1; *p; p++)
    if (*p == '/') { *p = '\0'; mkdir(tmp, 0777); *p = '/'; }
  mkdir(tmp, 0777);
}

static long avatar_mem_find(const char *hay, size_t hay_len, const char *needle, size_t needle_len) {
  if (needle_len == 0 || hay_len < needle_len) return -1;
  for (size_t i = 0; i + needle_len <= hay_len; i++)
    if (memcmp(hay + i, needle, needle_len) == 0) return (long)i;
  return -1;
}

// 解析首个文件 part：写 filename + content 指针(指向 body 内部) + content_len。成功 true
static bool avatar_first_file(const char *body, size_t body_len, char *filename, int fn_size,
                              const char **content, size_t *content_len) {
  filename[0] = '\0'; *content = NULL; *content_len = 0;
  if (!body || body_len < 4) return false;
  const char *eol = memchr(body, '\r', body_len);
  if (!eol) return false;
  size_t delim_len = (size_t)(eol - body);
  if (delim_len < 2 || delim_len >= 256) return false;
  char delim[260];
  memcpy(delim, body, delim_len);
  delim[delim_len] = '\0';

  long pos = 0;
  while (pos >= 0 && (size_t)pos < body_len) {
    long d = avatar_mem_find(body + pos, body_len - pos, delim, delim_len);
    if (d < 0) break;
    long part_start = pos + d + (long)delim_len;
    if (part_start + 2 <= (long)body_len && body[part_start] == '-' && body[part_start + 1] == '-') break;
    if (part_start + 2 <= (long)body_len && body[part_start] == '\r' && body[part_start + 1] == '\n') part_start += 2;
    long hdr_end = avatar_mem_find(body + part_start, body_len - part_start, "\r\n\r\n", 4);
    if (hdr_end < 0) break;
    long content_begin = part_start + hdr_end + 4;
    char headers[2048];
    long hlen = hdr_end < (long)sizeof(headers) - 1 ? hdr_end : (long)sizeof(headers) - 1;
    memcpy(headers, body + part_start, hlen);
    headers[hlen] = '\0';
    long next = avatar_mem_find(body + content_begin, body_len - content_begin, delim, delim_len);
    long content_finish = next < 0 ? (long)body_len : content_begin + next;
    long clen = content_finish - content_begin;
    if (clen >= 2 && body[content_begin + clen - 2] == '\r' && body[content_begin + clen - 1] == '\n') clen -= 2;

    char *fn = strstr(headers, "filename=\"");
    if (fn) {
      fn += strlen("filename=\"");
      char *fn_end = strchr(fn, '"');
      if (fn_end) {
        long l = fn_end - fn;
        if (l >= fn_size) l = fn_size - 1;
        memcpy(filename, fn, l);
        filename[l] = '\0';
      }
      *content = body + content_begin;
      *content_len = clen < 0 ? 0 : (size_t)clen;
      return true;
    }
    pos = content_finish;
  }
  return false;
}


// ===== 端点实现 =====

// GET /system/user/list
static enum MHD_Result h_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = authz_require(ctx, (const char *[]){ "system:user:query" }, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  // Data scope applies to the target user, consistently with the detail endpoint.
  char scope[2048] = "";
  if (!authz_data_scope(ctx, "dept", "su", scope, sizeof(scope))) return http_send_biz_error(conn, lang, "SESSION_EXPIRED");

  const char *user_name = qp(conn, "userName");
  const char *phone = qp(conn, "phonenumber");
  const char *status = qp(conn, "status");
  const char *dept_str = qp(conn, "deptId");
  long dept_id = dept_str ? atol(dept_str) : 0;
  const char *begin = qp(conn, "params[beginTime]");
  const char *end = qp(conn, "params[endTime]");
  const char *page_num_s = qp(conn, "pageNum");
  const char *page_size_s = qp(conn, "pageSize");
  int page_num = page_num_s ? atoi(page_num_s) : 1;
  int page_size = page_size_s ? atoi(page_size_s) : 10;

  // 业务时区日期范围串 → UTC（DB 存 UTC，禁止业务时区裸串直接比较），转换失败/空则不加该条件
  char lo[20], hi[20];
  const char *begin_use = (begin && biz_begin_to_utc(begin, g_env.biz_timezone, lo, sizeof(lo))) ? lo : NULL;
  const char *end_use = (end && biz_end_inclusive_to_utc(end, g_env.biz_timezone, hi, sizeof(hi))) ? hi : NULL;

  char *data = db_user_list_json(user_name, phone, status, dept_id, begin_use, end_use,
                                 scope, tenant_of(ctx), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /system/user （新增表单选项 getPostAndRole）
static enum MHD_Result h_options(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = authz_require(ctx, (const char *[]){ "system:user:add", "system:user:edit" }, 2, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char *data = db_user_options_json(tenant_of(ctx));
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /system/user/:userId （单用户详情 + 表单选项）
static enum MHD_Result h_one(struct MHD_Connection *conn, http_ctx_t *ctx, long user_id) {
  const char *lang = ctx->accept_language;
  const char *err = authz_require(ctx, (const char *[]){ "system:user:query" }, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char scope[2048] = "";
  if (!authz_data_scope(ctx, "dept", "su", scope, sizeof(scope))) return http_send_biz_error(conn, lang, "SESSION_EXPIRED");
  char *data = db_user_info_json(user_id, tenant_of(ctx), scope);
  if (!data) return http_send_biz_error(conn, lang, "NOT_FOUND");
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// POST /system/user （新增用户）
static enum MHD_Result h_add(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = authz_require(ctx, (const char *[]){ "system:user:add" }, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  // ReqAddSysUser: userName/nickName/password/status @IsString(必填); deptId @IsOptional @IsNumber;
  //   roleIds/postIds 必须数组（DTO 报 "roleIds 必须是数组"）
  {
    cJSON *un = cJSON_GetObjectItem(body, "userName");
    cJSON *nn = cJSON_GetObjectItem(body, "nickName");
    cJSON *pw = cJSON_GetObjectItem(body, "password");
    cJSON *st = cJSON_GetObjectItem(body, "status");
    cJSON *did = cJSON_GetObjectItem(body, "deptId");
    cJSON *rids = cJSON_GetObjectItem(body, "roleIds");
    cJSON *pids = cJSON_GetObjectItem(body, "postIds");
    if (!cJSON_IsString(un) || !cJSON_IsString(nn) || !cJSON_IsString(pw) || !cJSON_IsString(st)
        || (did && !cJSON_IsNull(did) && !cJSON_IsNumber(did))
        || (rids && !cJSON_IsNull(rids) && !cJSON_IsArray(rids))
        || (pids && !cJSON_IsNull(pids) && !cJSON_IsArray(pids))) {
      cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
    }
  }

  const char *user_name = jstr(body, "userName", "");
  // 用户名排重（按租户 + 未删除）
  if (db_user_name_exists(user_name, tenant_of(ctx), 0)) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "该用户名已存在，请更换");
  }
  // 租户账号数上限校验（对齐 validAccountCount：多租户开 + 非系统租户(0) + account_count>0 才限）
  if (g_env.tenant_enable) {
    long tid = ctx->auth_tenant_id;
    if (tid != 0) {
      long limit = db_tenant_account_limit(tid);
      if (limit > 0 && db_tenant_user_count(tid) + 1 > limit) {
        cJSON_Delete(body);
        char msg[128];
        snprintf(msg, sizeof(msg), "当前租户账号数已达上限（%ld），无法新增", limit);
        return http_send_error(conn, lang, 500, msg);
      }
    }
  }

  char cur_name[128];
  authz_current_user_name(ctx, cur_name, sizeof(cur_name));
  char hashed[80];
  bcrypt_hash(jstr(body, "password", ""), hashed, sizeof(hashed));

  long role_ids[64], post_ids[64];
  int role_count = jarr(body, "roleIds", role_ids, 64);
  int post_count = jarr(body, "postIds", post_ids, 64);

  db_result_t r = db_user_add(user_name, jstr(body, "nickName", ""), hashed,
                              jstr(body, "email", NULL), jstr(body, "phonenumber", NULL),
                              jstr(body, "sex", "0"), jstr(body, "status", "0"),
                              jstr(body, "remark", ""), jnum(body, "deptId", 0),
                              cur_name, tenant_of(ctx),
                              post_ids, post_count, role_ids, role_count);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : "操作失败");
  db_oper_log_insert("用户管理", "2", "UserController.add()", "POST", cur_name, "",
                     ctx->path, ctx->client_ip, ctx->body, 0, NULL);
  return http_send_ok(conn, lang, NULL);
}

// PUT /system/user （编辑用户）
static enum MHD_Result h_update(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = authz_require(ctx, (const char *[]){ "system:user:edit" }, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long user_id = jnum(body, "userId", 0);
  // 超管账号(user_id=1)不经用户管理编辑
  if (user_id == SUPER_ADMIN_USER_ID) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "FORBIDDEN"); }
  // 存在性 + 租户校验
  if (!db_user_exists_in_tenant(user_id, tenant_of(ctx))) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "用户不存在或不属于当前租户");
  }
  // 用户名排重（排除自身）
  const char *user_name = jstr(body, "userName", "");
  if (user_name[0] && db_user_name_exists(user_name, tenant_of(ctx), user_id)) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "该用户名已存在，请更换");
  }

  char cur_name[128];
  authz_current_user_name(ctx, cur_name, sizeof(cur_name));
  long role_ids[64], post_ids[64];
  int role_count = jarr(body, "roleIds", role_ids, 64);
  int post_count = jarr(body, "postIds", post_ids, 64);

  db_result_t r = db_user_update(user_id, jstr(body, "nickName", ""), jstr(body, "email", NULL),
                                 jstr(body, "phonenumber", NULL), jstr(body, "sex", "0"),
                                 jstr(body, "status", "0"), jstr(body, "remark", ""),
                                 jnum(body, "deptId", 0), cur_name, tenant_of(ctx),
                                 post_ids, post_count, role_ids, role_count);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : "操作失败");
  // 角色/部门/状态可能变，失效该用户登录态
  authz_clear_user_session_cache(user_id);
  db_oper_log_insert("用户管理", "3", "UserController.update()", "PUT", cur_name, "",
                     ctx->path, ctx->client_ip, ctx->body, 0, NULL);
  return http_send_ok(conn, lang, NULL);
}

// DELETE /system/user/:userIds （软删，逗号串）
static enum MHD_Result h_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *err = authz_require(ctx, (const char *[]){ "system:user:remove" }, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  long ids[256];
  int count = parse_id_list(ids_str, ids, 256);
  for (int i = 0; i < count; i++)
    if (ids[i] == SUPER_ADMIN_USER_ID) return http_send_error(conn, lang, 500, "超级管理员账号不允许删除");

  char cur_name[128];
  authz_current_user_name(ctx, cur_name, sizeof(cur_name));
  db_result_t r = db_user_delete(ids, count, cur_name, tenant_of(ctx));
  if (!r.ok) return http_send_error(conn, lang, 500, "操作失败");
  for (int i = 0; i < count; i++) authz_clear_user_session_cache(ids[i]);
  db_oper_log_insert("用户管理", "4", "UserController.delete()", "DELETE", cur_name, "",
                     ctx->path, ctx->client_ip, ids_str, 0, NULL);
  return http_send_ok(conn, lang, NULL);
}

// PUT /system/user/resetPwd
static enum MHD_Result h_reset_pwd(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = authz_require(ctx, (const char *[]){ "system:user:resetPwd" }, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long user_id = jnum(body, "userId", 0);
  if (user_id == SUPER_ADMIN_USER_ID) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "FORBIDDEN"); }
  if (!db_user_exists_in_tenant(user_id, tenant_of(ctx))) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "用户不存在或不属于当前租户");
  }
  char hashed[80];
  bcrypt_hash(jstr(body, "password", ""), hashed, sizeof(hashed));
  char cur_name[128];
  authz_current_user_name(ctx, cur_name, sizeof(cur_name));
  db_result_t r = db_user_reset_pwd(user_id, hashed, cur_name, tenant_of(ctx));
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, "操作失败");
  authz_clear_user_session_cache(user_id);
  return http_send_ok(conn, lang, NULL);
}

// PUT /system/user/changeStatus
static enum MHD_Result h_change_status(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = authz_require(ctx, (const char *[]){ "system:user:edit" }, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long user_id = jnum(body, "userId", 0);
  if (user_id == SUPER_ADMIN_USER_ID) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "FORBIDDEN"); }
  const char *status = jstr(body, "status", "0");
  char cur_name[128];
  authz_current_user_name(ctx, cur_name, sizeof(cur_name));
  db_result_t r = db_user_change_status(user_id, status, cur_name, tenant_of(ctx));
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, "操作失败");
  authz_clear_user_session_cache(user_id);
  return http_send_ok(conn, lang, NULL);
}

// GET /system/user/authRole/:userId
static enum MHD_Result h_auth_role(struct MHD_Connection *conn, http_ctx_t *ctx, long user_id) {
  const char *lang = ctx->accept_language;
  const char *err = authz_require(ctx, (const char *[]){ "system:user:edit" }, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char *data = db_user_auth_role_json(user_id, tenant_of(ctx));
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// PUT /system/user/authRole （userId + roleIds 逗号串在 query）
static enum MHD_Result h_update_auth_role(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = authz_require(ctx, (const char *[]){ "system:user:edit" }, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  const char *uid_s = qp(conn, "userId");
  const char *role_ids_s = qp(conn, "roleIds");
  long user_id = uid_s ? atol(uid_s) : 0;
  if (user_id == SUPER_ADMIN_USER_ID) return http_send_biz_error(conn, lang, "FORBIDDEN");
  if (!db_user_exists_in_tenant(user_id, tenant_of(ctx)))
    return http_send_error(conn, lang, 500, "用户不存在或不属于当前租户");

  long role_ids[64];
  int role_count = parse_id_list(role_ids_s, role_ids, 64);
  char cur_name[128];
  authz_current_user_name(ctx, cur_name, sizeof(cur_name));
  db_result_t r = db_user_update_auth_role(user_id, role_ids, role_count, cur_name, tenant_of(ctx));
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : "操作失败");
  // 用户角色变更后失效登录态
  authz_clear_user_session_cache(user_id);
  return http_send_ok(conn, lang, NULL);
}

// GET /system/user/profile （个人资料，仅需登录）
static enum MHD_Result h_profile(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  char *data = db_user_profile_json(ctx->auth_user_id, tenant_of(ctx));
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// PUT /system/user/profile （更新个人资料，仅需登录）
static enum MHD_Result h_update_profile(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_user_update_profile(ctx->auth_user_id, jstr(body, "nickName", NULL),
                                         jstr(body, "phonenumber", NULL), jstr(body, "email", NULL),
                                         jstr(body, "sex", "0"), tenant_of(ctx));
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, "操作失败");
  char cur_name[128];
  authz_current_user_name(ctx, cur_name, sizeof(cur_name));
  db_oper_log_insert("用户管理", "3", "UserController.updataProfile()", "PUT", cur_name, "",
                     ctx->path, ctx->client_ip, ctx->body, 0, NULL);
  return http_send_ok(conn, lang, NULL);
}

// PUT /system/user/profile/updatePwd （改自己密码，仅需登录）
static enum MHD_Result h_update_self_pwd(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *old_pwd = jstr(body, "oldPassword", "");
  const char *new_pwd = jstr(body, "newPassword", "");

  char stored[128];
  if (!db_user_password(ctx->auth_user_id, tenant_of(ctx), stored, sizeof(stored))) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "用户不存在");
  }
  if (stored[0] == '\0' || bcrypt_checkpw(old_pwd, stored) != 0) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "旧密码错误");
  }
  char hashed[80];
  bcrypt_hash(new_pwd, hashed, sizeof(hashed));
  db_result_t r = db_user_self_pwd(ctx->auth_user_id, hashed, tenant_of(ctx));
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, "操作失败");
  // 改密后失效登录态强制重登
  authz_clear_user_session_cache(ctx->auth_user_id);
  char cur_name[128];
  authz_current_user_name(ctx, cur_name, sizeof(cur_name));
  // isSaveRequestData=false：不记录请求体（含明文密码）
  db_oper_log_insert("用户管理", "3", "UserController.updateSelfPwd()", "PUT", cur_name, "",
                     ctx->path, ctx->client_ip, "", 0, NULL);
  return http_send_ok(conn, lang, NULL);
}

// POST /system/user/profile/avatar （上传头像，仅需登录）
static enum MHD_Result h_avatar(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  char filename[256];
  const char *content = NULL;
  size_t content_len = 0;
  if (!avatar_first_file(ctx->body, ctx->body_len, filename, sizeof(filename), &content, &content_len) || !filename[0])
    return http_send_error(conn, lang, 400, "未接收到上传文件");

  char ext[32];
  avatar_lower_ext(filename, ext, sizeof(ext));
  if (!avatar_ext_allowed(ext))
    return http_send_error(conn, lang, 400, "不支持的头像文件类型");
  if (content_len > AVATAR_MAX_FILE_SIZE)
    return http_send_error(conn, lang, 400, "上传文件超过大小限制(20MB)");

  char date[16], uuid[40];
  avatar_date_prefix(date, sizeof(date));
  avatar_gen_uuid(uuid, sizeof(uuid));
  char storage_path[128];
  snprintf(storage_path, sizeof(storage_path), "%s/%s.%s", date, uuid, ext);
  char full[1280];
  snprintf(full, sizeof(full), "%s/%s", g_env.upload_path, storage_path);
  char dircopy[1280];
  snprintf(dircopy, sizeof(dircopy), "%s", full);
  char *slash = strrchr(dircopy, '/');
  if (slash) { *slash = '\0'; avatar_mkdir_p(dircopy); }
  FILE *fp = fopen(full, "wb");
  if (!fp) { log_error("user", "头像落盘失败: %s", full); return http_send_error(conn, lang, 500, "文件落盘失败"); }
  size_t w = fwrite(content, 1, content_len, fp);
  fclose(fp);
  if (w != content_len) { log_error("user", "头像写入不完整: %s", full); return http_send_error(conn, lang, 500, "文件落盘失败"); }

  char url[1024];
  snprintf(url, sizeof(url), "/upload/%s", storage_path);
  db_result_t r = db_user_update_avatar(ctx->auth_user_id, url, tenant_of(ctx));
  if (!r.ok) return http_send_error(conn, lang, 500, "操作失败");

  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "imgUrl", url);
  char *djson = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  return ret;
}

// ===== 路由接入 =====
// 主 router 调用：命中 /system/user* 则置 *matched=true 跑 JWT 守卫 + 分发并返回响应；
// 否则置 *matched=false 让 router 继续分发（对齐 dept/menu/role 模块签名约定）
enum MHD_Result register_user_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *path = ctx->path;
  const char *method = ctx->method;
  *matched = false;
  if (strncmp(path, "/system/user", 12) != 0) return MHD_NO;
  // 仅 /system/user 或 /system/user/... 命中（防 /system/userX 误匹配）
  if (path[12] != '\0' && path[12] != '/') return MHD_NO;
  *matched = true;

  const char *lang = ctx->accept_language;
  // 所有 system/user 端点需登录：先跑 JWT 守卫注入 auth_user_id
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  // 精确路径（profile/pref 须先于 :userId 通配）
  if (strcmp(method, "GET") == 0 && strcmp(path, "/system/user/list") == 0) return h_list(conn, ctx);
  if (strcmp(method, "GET") == 0 && strcmp(path, "/system/user") == 0) return h_options(conn, ctx);
  if (strcmp(method, "GET") == 0 && strcmp(path, "/system/user/profile") == 0) return h_profile(conn, ctx);
  if (strcmp(method, "PUT") == 0 && strcmp(path, "/system/user/profile") == 0) return h_update_profile(conn, ctx);
  if (strcmp(method, "PUT") == 0 && strcmp(path, "/system/user/profile/updatePwd") == 0) return h_update_self_pwd(conn, ctx);
  if (strcmp(method, "POST") == 0 && strcmp(path, "/system/user/profile/avatar") == 0) return h_avatar(conn, ctx);
  if (strcmp(method, "POST") == 0 && strcmp(path, "/system/user") == 0) return h_add(conn, ctx);
  if (strcmp(method, "PUT") == 0 && strcmp(path, "/system/user") == 0) return h_update(conn, ctx);
  if (strcmp(method, "PUT") == 0 && strcmp(path, "/system/user/resetPwd") == 0) return h_reset_pwd(conn, ctx);
  if (strcmp(method, "PUT") == 0 && strcmp(path, "/system/user/changeStatus") == 0) return h_change_status(conn, ctx);
  if (strcmp(method, "PUT") == 0 && strcmp(path, "/system/user/authRole") == 0) return h_update_auth_role(conn, ctx);
  // GET /system/user/authRole/:userId
  if (strcmp(method, "GET") == 0 && strncmp(path, "/system/user/authRole/", 22) == 0)
    return h_auth_role(conn, ctx, atol(path + 22));
  // GET /system/user/:userId
  if (strcmp(method, "GET") == 0 && strncmp(path, "/system/user/", 13) == 0)
    return h_one(conn, ctx, atol(path + 13));
  // DELETE /system/user/:userIds
  if (strcmp(method, "DELETE") == 0 && strncmp(path, "/system/user/", 13) == 0)
    return h_delete(conn, ctx, path + 13);

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

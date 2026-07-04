// 文件管理端点（infra/file）：上传 / 下载 / 列表 / 删除 + 存储配置 CRUD
// 逐字对齐 NestJS infra/file.{service,controller}.ts + server_cpp FileController.cc / FileService.cc
//
// 上传安全（逐字对齐 NestJS uploadFileFilter）：扩展名白名单（图片+常见文档），拒 .html/.svg/.js 防 XSS/钓鱼；
//   最大 20MB；按 yyyy/MM/dd/UUID.ext 生成存储 key。
// 密钥打码：存储配置 config 内 accessKey/secretKey/password 出参打码 ******；更新时打码值/空保持原值（mergeConfigSecrets）。
// 存储后端：server_c 仅实现 local（本地落盘），s3/ftp/sftp 抛「不支持的存储类型」（见 knownGaps）。
// 鉴权：所有端点内部跑 auth_guard + infra:file:* / infra:file-config:* 权限串。
// 上传 multipart 解析：main.c 把请求体原样累积进 ctx->body/body_len，本文件自解析（boundary 取自体首行）。
#include "handlers.h"
#include "common/authz.h"
#include "modules/infra/db_file.h"
#include "common/http.h"
#include "common/log.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#define MAX_FILE_SIZE (20 * 1024 * 1024)  // 20MB（对齐 NestJS UPLOAD_MAX_FILE_SIZE）

static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// body JSON 取字符串字段（缺失/null → def）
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

// 取扩展名（小写，不含点）；无扩展名返回空。复刻 cpp lowerExt
static void lower_ext(const char *name, char *out, int size) {
  out[0] = '\0';
  if (!name) return;
  const char *base = name;
  const char *slash = strrchr(name, '/');
  if (slash) base = slash + 1;
  const char *bslash = strrchr(base, '\\');
  if (bslash) base = bslash + 1;
  const char *dot = strrchr(base, '.');
  if (!dot || dot == base) return;  // 无点或以点开头
  int i = 0;
  for (const char *p = dot + 1; *p && i < size - 1; p++) out[i++] = (char)tolower((unsigned char)*p);
  out[i] = '\0';
}

// 上传白名单（逐字对齐 NestJS uploadFileFilter / cpp allowedExts）
static bool ext_allowed(const char *ext) {
  static const char *allow[] = { "jpg", "jpeg", "png", "gif", "webp", "bmp", "ico",
                                 "pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "csv", "txt", "zip" };
  for (int i = 0; i < (int)(sizeof(allow) / sizeof(allow[0])); i++) {
    if (strcmp(ext, allow[i]) == 0) return true;
  }
  return false;
}

// 复刻 JS encodeURIComponent：不转义 A-Za-z0-9 与 - _ . ! ~ * ' ( )
static void encode_uri_component(const char *str, char *out, int size) {
  static const char *unreserved = "-_.!~*'()";
  int o = 0;
  for (const unsigned char *p = (const unsigned char *)str; *p && o < size - 4; p++) {
    if (isalnum(*p) || strchr(unreserved, *p)) {
      out[o++] = (char)*p;
    } else {
      o += snprintf(out + o, size - o, "%%%02X", *p);
    }
  }
  out[o] = '\0';
}

// 32 hex uuid，强随机优先 /dev/urandom（避免同秒上传碰撞覆盖文件，对齐 common.c）
static void gen_uuid(char *out, int size) {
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

// yyyy/MM/dd（UTC，对齐 NestJS DateTime.now().toFormat）
static void date_prefix(char *out, int size) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y/%m/%d", &tmv);
}

// 递归 mkdir -p
static void mkdir_p(const char *path) {
  char tmp[1024];
  snprintf(tmp, sizeof(tmp), "%s", path);
  for (char *p = tmp + 1; *p; p++) {
    if (*p == '/') { *p = '\0'; mkdir(tmp, 0777); *p = '/'; }
  }
  mkdir(tmp, 0777);
}

// ========== 本地存储后端（server_c 仅实现 local）==========

// 从 config JSON 取 basePath（缺失返回空串），domain（缺失返回空串）
static void config_local_paths(const char *config_json, char *base_path, int bp_size, char *domain, int d_size) {
  base_path[0] = '\0'; domain[0] = '\0';
  cJSON *cfg = cJSON_Parse(config_json ? config_json : "{}");
  if (cfg) {
    cJSON *b = cJSON_GetObjectItem(cfg, "basePath");
    cJSON *d = cJSON_GetObjectItem(cfg, "domain");
    if (cJSON_IsString(b)) snprintf(base_path, bp_size, "%s", b->valuestring);
    if (cJSON_IsString(d)) snprintf(domain, d_size, "%s", d->valuestring);
    cJSON_Delete(cfg);
  }
}

// 本地落盘：basePath + storage_path，mkdir -p 后写入。返回 url（domain + "/" + storage_path）写入 out_url
// 失败返回 false
static bool local_upload(const char *config_json, const char *storage_path,
                         const char *content, size_t content_len, char *out_url, int url_size) {
  char base_path[512], domain[512];
  config_local_paths(config_json, base_path, sizeof(base_path), domain, sizeof(domain));
  char full[1280];
  snprintf(full, sizeof(full), "%s/%s", base_path, storage_path);
  // mkdir 父目录
  char dircopy[1280];
  snprintf(dircopy, sizeof(dircopy), "%s", full);
  char *slash = strrchr(dircopy, '/');
  if (slash) { *slash = '\0'; mkdir_p(dircopy); }
  FILE *fp = fopen(full, "wb");
  if (!fp) { log_error("file", "落盘失败: %s", full); return false; }
  size_t w = fwrite(content, 1, content_len, fp);
  fclose(fp);
  if (w != content_len) { log_error("file", "写入不完整: %s", full); return false; }
  snprintf(out_url, url_size, "%s/%s", domain, storage_path);
  return true;
}

// 本地读取：basePath + storage_path 读全部字节。返回 malloc 缓冲（调用方 free），*len 写长度；失败 NULL
static char *local_get_content(const char *config_json, const char *storage_path, size_t *len) {
  char base_path[512], domain[512];
  config_local_paths(config_json, base_path, sizeof(base_path), domain, sizeof(domain));
  char full[1280];
  snprintf(full, sizeof(full), "%s/%s", base_path, storage_path);
  FILE *fp = fopen(full, "rb");
  if (!fp) return NULL;
  fseek(fp, 0, SEEK_END);
  long sz = ftell(fp);
  fseek(fp, 0, SEEK_SET);
  if (sz < 0) { fclose(fp); return NULL; }
  char *buf = malloc(sz + 1);
  size_t r = fread(buf, 1, sz, fp);
  fclose(fp);
  buf[r] = '\0';
  *len = r;
  return buf;
}

// 本地删除：basePath + storage_path
static void local_delete(const char *config_json, const char *storage_path) {
  char base_path[512], domain[512];
  config_local_paths(config_json, base_path, sizeof(base_path), domain, sizeof(domain));
  char full[1280];
  snprintf(full, sizeof(full), "%s/%s", base_path, storage_path);
  if (remove(full) != 0) log_error("file", "删除文件失败: %s", full);
}

// ========== multipart/form-data 解析（自包含，从 body 首行取 boundary）==========

// 在 [hay, hay+hay_len) 中查找 needle（needle_len 字节）首次出现，返回偏移或 -1
static long mem_find(const char *hay, size_t hay_len, const char *needle, size_t needle_len) {
  if (needle_len == 0 || hay_len < needle_len) return -1;
  for (size_t i = 0; i + needle_len <= hay_len; i++) {
    if (memcmp(hay + i, needle, needle_len) == 0) return (long)i;
  }
  return -1;
}

// 解析第一个文件 part：写入 filename / mime / content 指针(指向 body 内部) + content_len。成功返回 true
static bool multipart_first_file(const char *body, size_t body_len, char *filename, int fn_size,
                                 char *mime, int mime_size, const char **content, size_t *content_len) {
  filename[0] = '\0'; mime[0] = '\0'; *content = NULL; *content_len = 0;
  if (!body || body_len < 4) return false;
  // 首行 "--<boundary>\r\n" → boundary 分隔符 "--<boundary>"
  const char *eol = memchr(body, '\r', body_len);
  if (!eol) return false;
  size_t delim_len = (size_t)(eol - body);
  if (delim_len < 2 || delim_len >= 256) return false;
  char delim[260];
  memcpy(delim, body, delim_len);
  delim[delim_len] = '\0';

  // 遍历 part：从首个 delim 后开始
  long pos = 0;
  while (pos >= 0 && (size_t)pos < body_len) {
    // 当前应指向一个 delim
    long d = mem_find(body + pos, body_len - pos, delim, delim_len);
    if (d < 0) break;
    long part_start = pos + d + (long)delim_len;
    // 结束标记 "--" → 收尾
    if (part_start + 2 <= (long)body_len && body[part_start] == '-' && body[part_start + 1] == '-') break;
    // 跳过 delim 后的 \r\n
    if (part_start + 2 <= (long)body_len && body[part_start] == '\r' && body[part_start + 1] == '\n') part_start += 2;
    // part 头部到 \r\n\r\n
    long hdr_end = mem_find(body + part_start, body_len - part_start, "\r\n\r\n", 4);
    if (hdr_end < 0) break;
    long headers_start = part_start;
    long content_begin = part_start + hdr_end + 4;
    // 头部块
    char headers[2048];
    long hlen = hdr_end < (long)sizeof(headers) - 1 ? hdr_end : (long)sizeof(headers) - 1;
    memcpy(headers, body + headers_start, hlen);
    headers[hlen] = '\0';
    // 下一个 delim 即 content 结束（前缀 \r\n）
    long next = mem_find(body + content_begin, body_len - content_begin, delim, delim_len);
    long content_finish = next < 0 ? (long)body_len : content_begin + next;
    // 剥尾部 \r\n
    long clen = content_finish - content_begin;
    if (clen >= 2 && body[content_begin + clen - 2] == '\r' && body[content_begin + clen - 1] == '\n') clen -= 2;

    // 是否文件 part：Content-Disposition 含 filename=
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
      // mime
      char *ct = strstr(headers, "Content-Type:");
      if (!ct) ct = strstr(headers, "content-type:");
      if (ct) {
        ct += strlen("Content-Type:");
        while (*ct == ' ') ct++;
        char *ct_end = strstr(ct, "\r\n");
        long l = ct_end ? ct_end - ct : (long)strlen(ct);
        if (l >= mime_size) l = mime_size - 1;
        memcpy(mime, ct, l);
        mime[l] = '\0';
      }
      *content = body + content_begin;
      *content_len = clen < 0 ? 0 : (size_t)clen;
      return true;
    }
    pos = content_finish;
  }
  return false;
}

// 脱敏占位/空判定（对齐 NestJS isMaskedOrEmpty：空串或纯 * 串视为「不修改」）
static bool is_masked_or_empty(const char *v) {
  if (!v || v[0] == '\0') return true;
  for (const char *p = v; *p; p++) if (*p != '*') return false;
  return true;
}

// 更新时密钥子键若打码值/留空，保持原值不覆盖（对齐 mergeConfigSecrets）。就地修改 incoming
static void merge_config_secrets(cJSON *incoming, cJSON *existing) {
  const char *keys[] = { "accessKey", "secretKey", "password" };
  for (int i = 0; i < 3; i++) {
    cJSON *inc = cJSON_GetObjectItem(incoming, keys[i]);
    const char *val = (inc && cJSON_IsString(inc)) ? inc->valuestring : NULL;
    if (is_masked_or_empty(val)) {
      cJSON *ex = existing ? cJSON_GetObjectItem(existing, keys[i]) : NULL;
      if (ex && cJSON_IsString(ex)) {
        cJSON_ReplaceItemInObject(incoming, keys[i], cJSON_CreateString(ex->valuestring));
      }
    }
  }
}

// storage 枚举校验（对齐 NestJS @IsIn(['local','s3','ftp','sftp'])）
static bool storage_valid(const char *s) {
  return s && (strcmp(s, "local") == 0 || strcmp(s, "s3") == 0 ||
               strcmp(s, "ftp") == 0 || strcmp(s, "sftp") == 0);
}

// ========== 上传 ==========
// POST /infra/file/upload，响应 { id, name, url, size }
static enum MHD_Result do_upload(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "infra:file:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char filename[256], mime[256];
  const char *content = NULL;
  size_t content_len = 0;
  if (!multipart_first_file(ctx->body, ctx->body_len, filename, sizeof(filename),
                            mime, sizeof(mime), &content, &content_len) || !filename[0]) {
    return http_send_error(conn, lang, 500, "未接收到上传文件");
  }
  // 扩展名白名单：非白名单一律拒绝（含无扩展名），防 XSS/钓鱼
  char ext[32];
  lower_ext(filename, ext, sizeof(ext));
  if (!ext_allowed(ext)) {
    char msg[128];
    snprintf(msg, sizeof(msg), "不支持的上传文件类型: %s", ext[0] ? ext : "无扩展名");
    return http_send_error(conn, lang, 400, msg);
  }
  // 大小上限 20MB
  if (content_len > MAX_FILE_SIZE) return http_send_error(conn, lang, 400, "上传文件超过大小限制(20MB)");

  // 取主配置
  file_master_config_t mc = db_file_master_config();
  if (!mc.found) {
    if (mc.config_json) free(mc.config_json);
    return http_send_error(conn, lang, 500, "未配置主文件存储，请先在文件配置中设置主配置");
  }
  if (strcmp(mc.storage, "local") != 0) {
    free(mc.config_json);
    return http_send_error(conn, lang, 500, "server_c 仅支持 local 存储后端");
  }

  // storage key = yyyy/MM/dd/UUID.ext
  char date[16], uuid[40];
  date_prefix(date, sizeof(date));
  gen_uuid(uuid, sizeof(uuid));
  char dot_ext[36] = "";
  if (ext[0]) snprintf(dot_ext, sizeof(dot_ext), ".%s", ext);
  char storage_path[128];
  snprintf(storage_path, sizeof(storage_path), "%s/%s%s", date, uuid, dot_ext);

  char url[1024];
  const char *mime_use = mime[0] ? mime : "application/octet-stream";
  if (!local_upload(mc.config_json, storage_path, content, content_len, url, sizeof(url))) {
    free(mc.config_json);
    return http_send_error(conn, lang, 500, "文件落盘失败");
  }

  db_result_t r = db_file_insert_record(mc.id, filename, storage_path, url, mime_use, (long)content_len);
  free(mc.config_json);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddNumberToObject(data, "id", (double)r.affected);
  cJSON_AddStringToObject(data, "name", filename);
  cJSON_AddStringToObject(data, "url", url);
  cJSON_AddNumberToObject(data, "size", (double)content_len);
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

// ========== 下载 ==========
// GET /infra/file/download/:id，需登录 + infra:file:query（防匿名按自增 id 枚举 IDOR）。直接写字节，不走信封
static enum MHD_Result do_download(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "infra:file:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  file_record_t rec = db_file_get_record(id);
  if (!rec.found) {
    if (rec.config_json) free(rec.config_json);
    return http_send_error(conn, lang, 500, "文件不存在");
  }
  if (!rec.config_found) {
    if (rec.config_json) free(rec.config_json);
    return http_send_error(conn, lang, 500, "文件存储配置不存在");
  }
  if (strcmp(rec.storage, "local") != 0) {
    free(rec.config_json);
    return http_send_error(conn, lang, 500, "server_c 仅支持 local 存储后端");
  }
  size_t len = 0;
  char *content = local_get_content(rec.config_json, rec.path, &len);
  free(rec.config_json);
  if (!content) return http_send_error(conn, lang, 500, "文件读取失败");

  char encoded[600];
  encode_uri_component(rec.name, encoded, sizeof(encoded));
  char disp[700];
  snprintf(disp, sizeof(disp), "attachment; filename=\"%s\"", encoded);

  struct MHD_Response *resp = MHD_create_response_from_buffer(len, content, MHD_RESPMEM_MUST_FREE);
  MHD_add_response_header(resp, "Content-Type", rec.type[0] ? rec.type : "application/octet-stream");
  MHD_add_response_header(resp, "Content-Disposition", disp);
  MHD_add_response_header(resp, "Access-Control-Allow-Origin", "*");
  enum MHD_Result ret = MHD_queue_response(conn, 200, resp);
  MHD_destroy_response(resp);
  return ret;
}

// ========== 文件列表 / 删除 ==========
static enum MHD_Result do_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "infra:file:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  int pn = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int ps = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_file_list_json(q(conn, "name"), pn, ps);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result do_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "infra:file:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  long ids[256];
  int cnt = parse_id_list(ids_str, ids, 256);
  if (cnt <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  // 先删盘（仅 local），再删 DB 记录
  file_del_item_t items[256];
  int n = db_file_load_del_items(ids, cnt, items, 256);
  for (int i = 0; i < n; i++) {
    if (strcmp(items[i].storage, "local") == 0) local_delete(items[i].config_json, items[i].path);
    if (items[i].config_json) free(items[i].config_json);
  }
  db_file_delete_records(ids, cnt);
  return http_send_ok(conn, lang, NULL);
}

// ========== 存储配置 CRUD ==========
static enum MHD_Result do_config_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "infra:file-config:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  int pn = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int ps = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_file_config_list_json(q(conn, "name"), pn, ps);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result do_config_add(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "infra:file-config:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *storage = body_str(body, "storage", "local");
  if (!storage_valid(storage)) {
    cJSON_Delete(body);
    return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }
  cJSON *config = cJSON_GetObjectItem(body, "config");
  char *config_json = config ? cJSON_PrintUnformatted(config) : strdup("{}");
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_file_config_add(body_str(body, "name", ""), storage,
                                     config_json, body_str(body, "master", "0"), user_name);
  free(config_json);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result do_config_update(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "infra:file-config:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *storage = body_str(body, "storage", "local");
  if (!storage_valid(storage)) {
    cJSON_Delete(body);
    return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }
  long id = body_long(body, "id", 0);
  // 取原 config 合并密钥子键（打码值/空保持原值，避免把 ****** 写回覆盖真实凭据）
  bool found = false;
  char *existing_json = db_file_config_get_config_json(id, &found);
  if (!found) {
    if (existing_json) free(existing_json);
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "存储配置不存在");
  }
  cJSON *incoming = cJSON_GetObjectItem(body, "config");
  cJSON *existing = cJSON_Parse(existing_json ? existing_json : "{}");
  if (incoming && cJSON_IsObject(incoming)) merge_config_secrets(incoming, existing);
  char *config_json = incoming ? cJSON_PrintUnformatted(incoming) : strdup("{}");
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_file_config_update(id, body_str(body, "name", ""), storage,
                                        config_json, body_str(body, "master", "0"), user_name);
  free(config_json);
  if (existing) cJSON_Delete(existing);
  if (existing_json) free(existing_json);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result do_config_set_master(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "infra:file-config:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_file_config_set_master(id, user_name);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result do_config_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "infra:file-config:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  long ids[256];
  int cnt = parse_id_list(ids_str, ids, 256);
  if (cnt <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_file_config_delete(ids, cnt);
  return http_send_ok(conn, lang, NULL);
}

// ========== 路由分发 ==========
// 配置路由 /infra/file/config* 必须先于文件通用路由判定，避免段冲突误判
enum MHD_Result register_file_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/infra/file";
  size_t blen = strlen(base);
  int hit = strcmp(p, base) == 0 || strncmp(p, "/infra/file/", 12) == 0;
  if (!hit) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;  // "/upload" | "/download/1" | "/config/list" | "/config" | "/config/1/master" | "/list" | "/1,2"

  // 上传 / 下载
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/upload") == 0) return do_upload(conn, ctx);
  if (strcmp(m, "GET") == 0 && strncmp(rest, "/download/", 10) == 0) return do_download(conn, ctx, atol(rest + 10));

  // 存储配置（先判定，避免被文件通用路由吞）
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/config/list") == 0) return do_config_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/config") == 0) return do_config_add(conn, ctx);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/config") == 0) return do_config_update(conn, ctx);
  if (strcmp(m, "PUT") == 0 && strncmp(rest, "/config/", 8) == 0) {
    const char *tail = rest + 8;
    const char *slash = strchr(tail, '/');
    if (slash && strcmp(slash, "/master") == 0) return do_config_set_master(conn, ctx, atol(tail));
  }
  if (strcmp(m, "DELETE") == 0 && strncmp(rest, "/config/", 8) == 0 && rest[8])
    return do_config_delete(conn, ctx, rest + 8);

  // 文件列表 / 删除
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return do_list(conn, ctx);
  if (strcmp(m, "DELETE") == 0 && rest[0] == '/' && rest[1] != '\0' && !strchr(rest + 1, '/'))
    return do_delete(conn, ctx, rest + 1);

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

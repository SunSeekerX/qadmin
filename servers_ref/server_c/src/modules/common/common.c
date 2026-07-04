// 通用上传端点（common/upload, common/uploads）
// 对齐 NestJS UploadController：落盘到 env.upload_path，按 yyyy/MM/dd/UUID.ext 生成 key，返回 /upload 前缀路径。
// 仅需登录（无权限串，与 NestJS 一致——controller 无 @RequiresPermissions）；扩展名白名单 + 20MB 上限。
// 响应 { fileName, originalname, mimetype, size }，经信封包进 data。
// multipart 解析自包含（main.c 把请求体原样累积进 ctx->body）。
#include "handlers.h"
#include "common/authz.h"
#include "common/env.h"
#include "common/time_util.h"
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

#define MAX_FILE_SIZE (20 * 1024 * 1024)

// 上传白名单（逐字对齐 NestJS uploadFileFilter：图片 + 常见文档，拒 .html/.svg/.js）
static bool ext_allowed(const char *ext) {
  static const char *allow[] = { "jpg", "jpeg", "png", "gif", "webp", "bmp", "ico",
                                 "pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "csv", "txt", "zip" };
  for (int i = 0; i < (int)(sizeof(allow) / sizeof(allow[0])); i++)
    if (strcmp(ext, allow[i]) == 0) return true;
  return false;
}

// 取小写扩展名（不含点），无扩展名写空串
static void lower_ext(const char *filename, char *out, int size) {
  out[0] = '\0';
  const char *dot = strrchr(filename, '.');
  if (!dot || !dot[1]) return;
  int o = 0;
  for (const char *p = dot + 1; *p && o < size - 1; p++) out[o++] = (char)tolower((unsigned char)*p);
  out[o] = '\0';
}

// 32 hex uuid，强随机优先 /dev/urandom（避免同秒碰撞覆盖文件）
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

static void date_prefix(char *out, int size) {
  // 业务日界目录（对齐 NestJS DateTime.now().toFormat('yyyy/MM/dd')，按业务时区分桶，多后端一致）
  biz_now_strftime(g_env.biz_timezone, "%Y/%m/%d", out, size);
}

static void mkdir_p(const char *path) {
  char tmp[1024];
  snprintf(tmp, sizeof(tmp), "%s", path);
  for (char *p = tmp + 1; *p; p++)
    if (*p == '/') { *p = '\0'; mkdir(tmp, 0777); *p = '/'; }
  mkdir(tmp, 0777);
}

static long mem_find(const char *hay, size_t hay_len, const char *needle, size_t needle_len) {
  if (needle_len == 0 || hay_len < needle_len) return -1;
  for (size_t i = 0; i + needle_len <= hay_len; i++)
    if (memcmp(hay + i, needle, needle_len) == 0) return (long)i;
  return -1;
}

// 落盘到 env.upload_path + storage_path，写 url（/upload + "/" + storage_path）到 out_url。失败 false
static bool save_upload(const char *storage_path, const char *content, size_t content_len,
                        char *out_url, int url_size) {
  char full[1280];
  snprintf(full, sizeof(full), "%s/%s", g_env.upload_path, storage_path);
  char dircopy[1280];
  snprintf(dircopy, sizeof(dircopy), "%s", full);
  char *slash = strrchr(dircopy, '/');
  if (slash) { *slash = '\0'; mkdir_p(dircopy); }
  FILE *fp = fopen(full, "wb");
  if (!fp) { log_error("common", "落盘失败: %s", full); return false; }
  size_t w = fwrite(content, 1, content_len, fp);
  fclose(fp);
  if (w != content_len) { log_error("common", "写入不完整: %s", full); return false; }
  snprintf(out_url, url_size, "/upload/%s", storage_path);
  return true;
}

// 校验 + 落盘单个 file part，构造 {fileName,originalname,mimetype,size} 对象（调用方加入数组/释放）。
// 校验失败把错误信息写 err_out 返回 NULL
static cJSON *handle_one_file(const char *filename, const char *mime, const char *content,
                              size_t content_len, char *err_out, int err_size) {
  char ext[32];
  lower_ext(filename, ext, sizeof(ext));
  if (!ext_allowed(ext)) {
    snprintf(err_out, err_size, "不支持的上传文件类型: %s", ext[0] ? ext : "无扩展名");
    return NULL;
  }
  if (content_len > MAX_FILE_SIZE) {
    snprintf(err_out, err_size, "上传文件超过大小限制(20MB)");
    return NULL;
  }
  char date[16], uuid[40];
  date_prefix(date, sizeof(date));
  gen_uuid(uuid, sizeof(uuid));
  char storage_path[128];
  snprintf(storage_path, sizeof(storage_path), "%s/%s.%s", date, uuid, ext);
  char url[1024];
  if (!save_upload(storage_path, content, content_len, url, sizeof(url))) {
    snprintf(err_out, err_size, "文件落盘失败");
    return NULL;
  }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "fileName", url);
  cJSON_AddStringToObject(o, "originalname", filename);
  cJSON_AddStringToObject(o, "mimetype", mime[0] ? mime : "application/octet-stream");
  cJSON_AddNumberToObject(o, "size", (double)content_len);
  return o;
}

// 遍历 multipart 所有 file part，对每个回调 cb（找到任一 part 返回数量）。max_files 限制
typedef void (*file_cb)(const char *filename, const char *mime, const char *content, size_t clen, void *ud);

static int multipart_each_file(const char *body, size_t body_len, int max_files, file_cb cb, void *ud) {
  if (!body || body_len < 4) return 0;
  const char *eol = memchr(body, '\r', body_len);
  if (!eol) return 0;
  size_t delim_len = (size_t)(eol - body);
  if (delim_len < 2 || delim_len >= 256) return 0;
  char delim[260];
  memcpy(delim, body, delim_len);
  delim[delim_len] = '\0';

  int count = 0;
  long pos = 0;
  while (pos >= 0 && (size_t)pos < body_len && count < max_files) {
    long d = mem_find(body + pos, body_len - pos, delim, delim_len);
    if (d < 0) break;
    long part_start = pos + d + (long)delim_len;
    if (part_start + 2 <= (long)body_len && body[part_start] == '-' && body[part_start + 1] == '-') break;
    if (part_start + 2 <= (long)body_len && body[part_start] == '\r' && body[part_start + 1] == '\n') part_start += 2;
    long hdr_end = mem_find(body + part_start, body_len - part_start, "\r\n\r\n", 4);
    if (hdr_end < 0) break;
    long content_begin = part_start + hdr_end + 4;
    char headers[2048];
    long hlen = hdr_end < (long)sizeof(headers) - 1 ? hdr_end : (long)sizeof(headers) - 1;
    memcpy(headers, body + part_start, hlen);
    headers[hlen] = '\0';
    long next = mem_find(body + content_begin, body_len - content_begin, delim, delim_len);
    long content_finish = next < 0 ? (long)body_len : content_begin + next;
    long clen = content_finish - content_begin;
    if (clen >= 2 && body[content_begin + clen - 2] == '\r' && body[content_begin + clen - 1] == '\n') clen -= 2;

    char *fn = strstr(headers, "filename=\"");
    if (fn) {
      char filename[256] = "", mime[256] = "";
      fn += strlen("filename=\"");
      char *fn_end = strchr(fn, '"');
      if (fn_end) {
        long l = fn_end - fn;
        if (l >= (long)sizeof(filename)) l = sizeof(filename) - 1;
        memcpy(filename, fn, l);
        filename[l] = '\0';
      }
      char *ct = strstr(headers, "Content-Type:");
      if (!ct) ct = strstr(headers, "content-type:");
      if (ct) {
        ct += strlen("Content-Type:");
        while (*ct == ' ') ct++;
        char *ct_end = strstr(ct, "\r\n");
        long l = ct_end ? ct_end - ct : (long)strlen(ct);
        if (l >= (long)sizeof(mime)) l = sizeof(mime) - 1;
        memcpy(mime, ct, l);
        mime[l] = '\0';
      }
      if (filename[0]) {
        cb(filename, mime, body + content_begin, clen < 0 ? 0 : (size_t)clen, ud);
        count++;
      }
    }
    pos = content_finish;
  }
  return count;
}

// ===== 单文件上传 POST /common/upload =====

typedef struct { cJSON *result; char err[128]; } single_ctx_t;

static void single_collect(const char *filename, const char *mime, const char *content, size_t clen, void *ud) {
  single_ctx_t *s = ud;
  if (s->result) return;  // 只取首个
  s->result = handle_one_file(filename, mime, content, clen, s->err, sizeof(s->err));
}

static enum MHD_Result do_upload_single(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  single_ctx_t s = { 0 };
  multipart_each_file(ctx->body, ctx->body_len, 1, single_collect, &s);
  if (!s.result) {
    // 无文件/校验失败均属客户端输入错误 → 400（对齐 NestJS：缺文件/不合法走 4xx，非服务端故障）
    return http_send_error(conn, lang, 400, s.err[0] ? s.err : "未接收到上传文件");
  }
  char *djson = cJSON_PrintUnformatted(s.result);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(s.result);
  return ret;
}

// ===== 多文件上传 POST /common/uploads（最多 20 个）=====

typedef struct { cJSON *arr; bool failed; char err[128]; } multi_ctx_t;

static void multi_collect(const char *filename, const char *mime, const char *content, size_t clen, void *ud) {
  multi_ctx_t *m = ud;
  if (m->failed) return;
  cJSON *o = handle_one_file(filename, mime, content, clen, m->err, sizeof(m->err));
  if (!o) { m->failed = true; return; }
  cJSON_AddItemToArray(m->arr, o);
}

static enum MHD_Result do_upload_multi(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  multi_ctx_t m = { 0 };
  m.arr = cJSON_CreateArray();
  multipart_each_file(ctx->body, ctx->body_len, 20, multi_collect, &m);
  if (m.failed) {
    cJSON_Delete(m.arr);
    return http_send_error(conn, lang, 400, m.err[0] ? m.err : "上传失败");
  }
  if (cJSON_GetArraySize(m.arr) == 0) {
    cJSON_Delete(m.arr);
    return http_send_error(conn, lang, 400, "未接收到上传文件");
  }
  char *djson = cJSON_PrintUnformatted(m.arr);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(m.arr);
  return ret;
}

enum MHD_Result register_common_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;
  if (strcmp(p, "/common/upload") != 0 && strcmp(p, "/common/uploads") != 0) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;
  // 仅需登录（无权限串，对齐 NestJS UploadController）
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  if (strcmp(m, "POST") == 0 && strcmp(p, "/common/upload") == 0) return do_upload_single(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(p, "/common/uploads") == 0) return do_upload_multi(conn, ctx);
  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

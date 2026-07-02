// 代码生成器端点（tool/gen）。逐字对齐 NestJS GenController
// 风格照 server_c 当前模块端点文件：register_gen_routes 内先 auth_guard，再各端点 authz_require 判 tool:gen:*
// gen 为平台级工具，无租户隔离。ZIP 下载用自包含 zip_writer（STORE 法），无第三方 zip 依赖
#include "handlers.h"
#include "common/authz.h"
#include "modules/tool/db_gen.h"
#include "modules/monitor/db_monlog.h"
#include "modules/tool/gen_templates.h"
#include "common/zip_writer.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#define GEN_MAX_COLUMNS 1024

static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// 解析逗号分隔 id 串到 out（最多 max），返回数量
static int parse_id_list(const char *str, long *out, int max) {
  int cnt = 0;
  if (!str) return 0;
  const char *p = str;
  while (*p && cnt < max) {
    char *end;
    long v = strtol(p, &end, 10);
    if (end == p) break;
    out[cnt++] = v;
    p = end;
    while (*p == ',') p++;
  }
  return cnt;
}

// 解析逗号分隔表名串到 out（malloc 各项），返回数量；调用方逐项 free + free(out 不需要，定长数组)
static int split_names(const char *str, char names[][256], int max) {
  int cnt = 0;
  if (!str) return 0;
  const char *p = str;
  while (*p && cnt < max) {
    const char *comma = strchr(p, ',');
    size_t len = comma ? (size_t)(comma - p) : strlen(p);
    if (len > 0 && len < 256) {
      memcpy(names[cnt], p, len);
      names[cnt][len] = '\0';
      cnt++;
    }
    if (!comma) break;
    p = comma + 1;
  }
  return cnt;
}

// ========== GET /tool/gen/list 已导入表分页 ==========
static enum MHD_Result do_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "tool:gen:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  int pn = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int ps = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_gen_list_json(q(conn, "tableName"), q(conn, "tableComment"), pn, ps);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// ========== GET /tool/gen/db/list 待导入表分页 ==========
static enum MHD_Result do_db_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "tool:gen:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  int pn = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int ps = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_gen_db_list_json(q(conn, "tableName"), q(conn, "tableComment"), pn, ps);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// ========== GET /tool/gen/:tableId 表 + 字段详情（{ info, rows, tables }）==========
static enum MHD_Result do_get_info(struct MHD_Connection *conn, http_ctx_t *ctx, long table_id) {
  const char *lang = ctx->accept_language;
  const char *perm = "tool:gen:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  gen_table_t t = db_gen_find_table_by_id(table_id);
  if (!t.found) return http_send_error(conn, lang, 500, "生成配置不存在");

  // info 表对象 + rows 列数组（直接复用 list_json 不便，这里单独序列化）
  gen_column_t *cols = malloc(sizeof(gen_column_t) * GEN_MAX_COLUMNS);
  int ncols = db_gen_load_columns(table_id, cols, GEN_MAX_COLUMNS);

  cJSON *info = cJSON_CreateObject();
  cJSON_AddNumberToObject(info, "tableId", (double)t.table_id);
  cJSON_AddStringToObject(info, "tableName", t.table_name);
  cJSON_AddStringToObject(info, "tableComment", t.table_comment);
  cJSON_AddStringToObject(info, "className", t.class_name);
  cJSON_AddStringToObject(info, "tplCategory", t.tpl_category);
  cJSON_AddStringToObject(info, "packageName", t.package_name);
  cJSON_AddStringToObject(info, "moduleName", t.module_name);
  cJSON_AddStringToObject(info, "businessName", t.business_name);
  cJSON_AddStringToObject(info, "functionName", t.function_name);
  cJSON_AddStringToObject(info, "functionAuthor", t.function_author);
  cJSON_AddStringToObject(info, "genType", t.gen_type);
  cJSON_AddStringToObject(info, "genPath", t.gen_path);
  if (t.parent_menu_id >= 0) cJSON_AddNumberToObject(info, "parentMenuId", (double)t.parent_menu_id);
  else cJSON_AddNullToObject(info, "parentMenuId");
  cJSON_AddStringToObject(info, "treeCode", t.tree_code);
  cJSON_AddStringToObject(info, "treeParentCode", t.tree_parent_code);
  cJSON_AddStringToObject(info, "treeName", t.tree_name);
  cJSON_AddStringToObject(info, "subTableName", t.sub_table_name);
  cJSON_AddStringToObject(info, "subTableFkName", t.sub_table_fk_name);

  cJSON *rows = cJSON_CreateArray();
  for (int i = 0; i < ncols; i++) {
    gen_column_t *c = &cols[i];
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "columnId", (double)c->column_id);
    cJSON_AddNumberToObject(o, "tableId", (double)c->table_id);
    cJSON_AddStringToObject(o, "columnName", c->column_name);
    cJSON_AddStringToObject(o, "columnComment", c->column_comment);
    cJSON_AddStringToObject(o, "columnType", c->column_type);
    cJSON_AddStringToObject(o, "javaType", c->java_type);
    cJSON_AddStringToObject(o, "javaField", c->java_field);
    cJSON_AddStringToObject(o, "isPk", c->is_pk);
    cJSON_AddStringToObject(o, "isIncrement", c->is_increment);
    cJSON_AddStringToObject(o, "isRequired", c->is_required);
    cJSON_AddStringToObject(o, "isInsert", c->is_insert);
    cJSON_AddStringToObject(o, "isEdit", c->is_edit);
    cJSON_AddStringToObject(o, "isList", c->is_list);
    cJSON_AddStringToObject(o, "isQuery", c->is_query);
    cJSON_AddStringToObject(o, "queryType", c->query_type);
    cJSON_AddStringToObject(o, "htmlType", c->html_type);
    cJSON_AddStringToObject(o, "dictType", c->dict_type);
    cJSON_AddNumberToObject(o, "sort", (double)c->sort);
    cJSON_AddItemToArray(rows, o);
  }
  free(cols);

  // info.columns 也挂上（前端 editTable 部分逻辑读 info.columns）
  cJSON_AddItemToObject(info, "columns", cJSON_Duplicate(rows, 1));

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "info", info);
  cJSON_AddItemToObject(data, "rows", rows);
  cJSON_AddItemToObject(data, "tables", cJSON_CreateArray());
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

// ========== POST /tool/gen/importTable 导入表（tables=a,b 查询参数）==========
static enum MHD_Result do_import(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "tool:gen:import";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char names[256][256];
  int cnt = split_names(q(conn, "tables"), names, 256);
  const char *ptrs[256];
  for (int i = 0; i < cnt; i++) ptrs[i] = names[i];
  db_result_t r = db_gen_import_tables(ptrs, cnt);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // @Log 操作审计（导入 businessType="7"，对齐 NestJS BusinessTypeEnum.import）
  char import_user[64];
  authz_current_user_name(ctx, import_user, sizeof(import_user));
  db_oper_log_insert("代码生成", "7", "GenController.importTable()",
    ctx->method, import_user, "", ctx->path, ctx->client_ip, ctx->body, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// ========== PUT /tool/gen 修改生成配置 ==========
static enum MHD_Result do_update(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "tool:gen:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  if (!ctx->body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_gen_update(ctx->body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // @Log 操作审计（修改 businessType="3"）
  char update_user[64];
  authz_current_user_name(ctx, update_user, sizeof(update_user));
  db_oper_log_insert("代码生成", "3", "GenController.update()",
    ctx->method, update_user, "", ctx->path, ctx->client_ip, ctx->body, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// ========== DELETE /tool/gen/:tableIds 删除 ==========
static enum MHD_Result do_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "tool:gen:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  long ids[256];
  int cnt = parse_id_list(ids_str, ids, 256);
  if (cnt <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_gen_delete(ids, cnt);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // @Log 操作审计（删除 businessType="4"）
  char delete_user[64];
  authz_current_user_name(ctx, delete_user, sizeof(delete_user));
  db_oper_log_insert("代码生成", "4", "GenController.delete()",
    ctx->method, delete_user, "", ctx->path, ctx->client_ip, ids_str, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// ========== GET /tool/gen/preview/:tableId 预览（{ 路径: 源码 }）==========
static enum MHD_Result do_preview(struct MHD_Connection *conn, http_ctx_t *ctx, long table_id) {
  const char *lang = ctx->accept_language;
  const char *perm = "tool:gen:preview";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  gen_table_t t = db_gen_find_table_by_id(table_id);
  if (!t.found) return http_send_error(conn, lang, 500, "生成配置不存在");
  gen_column_t *cols = malloc(sizeof(gen_column_t) * GEN_MAX_COLUMNS);
  int ncols = db_gen_load_columns(table_id, cols, GEN_MAX_COLUMNS);
  char *files = gen_render_all_json(&t, cols, ncols);
  free(cols);
  enum MHD_Result ret = http_send_ok(conn, lang, files);
  free(files);
  return ret;
}

// ========== GET /tool/gen/synchDb/:tableName 同步表结构 ==========
static enum MHD_Result do_synch_db(struct MHD_Connection *conn, http_ctx_t *ctx, const char *table_name) {
  const char *lang = ctx->accept_language;
  const char *perm = "tool:gen:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  db_result_t r = db_gen_synch_db(table_name);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// 递归 mkdir -p（路径越界已在 resolve 处校验）
static void mkdir_p(const char *path) {
  char tmp[1024];
  snprintf(tmp, sizeof(tmp), "%s", path);
  for (char *p = tmp + 1; *p; p++) {
    if (*p == '/') { *p = '\0'; mkdir(tmp, 0777); *p = '/'; }
  }
  mkdir(tmp, 0777);
}

// ========== GET /tool/gen/genCode/:tableName 生成到沙箱磁盘 ==========
// 输出限定在 codegen-output 沙箱内（防代码生成权限放大成任意路径写文件）
static enum MHD_Result do_gen_code(struct MHD_Connection *conn, http_ctx_t *ctx, const char *table_name) {
  const char *lang = ctx->accept_language;
  const char *perm = "tool:gen:code";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  gen_table_t t = db_gen_find_table_by_name(table_name);
  if (!t.found) return http_send_error(conn, lang, 500, "未导入该表，请先导入");
  gen_column_t *cols = malloc(sizeof(gen_column_t) * GEN_MAX_COLUMNS);
  int ncols = db_gen_load_columns(t.table_id, cols, GEN_MAX_COLUMNS);
  char *files_json = gen_render_all_json(&t, cols, ncols);
  free(cols);

  // 沙箱子目录：对齐 NestJS resolveOutDir——genType=1 且 genPath 非空非 "/" 用 genPath，否则用 businessName
  // genPath 同样作沙箱内子路径（剥首部斜杠 + 禁 .. 逃逸），不允许绝对/越界
  char sub[256];
  const char *sub_src = (strcmp(t.gen_type, "1") == 0 && t.gen_path[0] && strcmp(t.gen_path, "/") != 0)
                          ? t.gen_path
                          : (t.business_name[0] ? t.business_name : "gen");
  snprintf(sub, sizeof(sub), "%s", sub_src);
  // 简单清洗：剥首部斜杠，禁 .. 逃逸
  char *subp = sub;
  while (*subp == '/' || *subp == '\\') subp++;
  if (strstr(subp, "..")) { free(files_json); return http_send_error(conn, lang, 500, "生成路径越界"); }

  char out_dir[600];
  snprintf(out_dir, sizeof(out_dir), "codegen-output/%s", subp);

  cJSON *files = cJSON_Parse(files_json);
  if (files) {
    cJSON *item = NULL;
    cJSON_ArrayForEach(item, files) {
      const char *rel = item->string;
      const char *content = cJSON_GetStringValue(item);
      if (!rel || !content) continue;
      char full[1200];
      snprintf(full, sizeof(full), "%s/%s", out_dir, rel);
      // mkdir 父目录
      char dircopy[1200];
      snprintf(dircopy, sizeof(dircopy), "%s", full);
      char *slash = strrchr(dircopy, '/');
      if (slash) { *slash = '\0'; mkdir_p(dircopy); }
      FILE *fp = fopen(full, "wb");
      if (fp) { fwrite(content, 1, strlen(content), fp); fclose(fp); }
    }
    cJSON_Delete(files);
  }
  free(files_json);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "path", out_dir);
  char *djson = cJSON_PrintUnformatted(data);
  // @Log 操作审计（代码生成 businessType="1" other）
  char gen_user[64];
  authz_current_user_name(ctx, gen_user, sizeof(gen_user));
  db_oper_log_insert("代码生成", "1", "GenController.genCode()",
    ctx->method, gen_user, "", ctx->path, ctx->client_ip, table_name, 0, "");
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

// 把一个表的产物追加到 zip
static void append_table_to_zip(zip_writer_t *zw, gen_table_t *t) {
  gen_column_t *cols = malloc(sizeof(gen_column_t) * GEN_MAX_COLUMNS);
  int ncols = db_gen_load_columns(t->table_id, cols, GEN_MAX_COLUMNS);
  char *files_json = gen_render_all_json(t, cols, ncols);
  free(cols);
  cJSON *files = cJSON_Parse(files_json);
  if (files) {
    cJSON *item = NULL;
    cJSON_ArrayForEach(item, files) {
      const char *rel = item->string;
      const char *content = cJSON_GetStringValue(item);
      if (rel && content) zip_writer_add(zw, rel, content, strlen(content));
    }
    cJSON_Delete(files);
  }
  free(files_json);
}

// ========== GET /tool/gen/batchGenCode?tables=a,b 多表打包 zip 下载 ==========
static enum MHD_Result do_batch_gen_code(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "tool:gen:code";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char names[256][256];
  int cnt = split_names(q(conn, "tables"), names, 256);
  if (cnt <= 0) return http_send_error(conn, lang, 500, "未选择要生成的表");

  zip_writer_t *zw = zip_writer_new();
  int rendered = 0;
  for (int i = 0; i < cnt; i++) {
    gen_table_t t = db_gen_find_table_by_name(names[i]);
    if (!t.found) continue;
    append_table_to_zip(zw, &t);
    rendered++;
  }
  if (rendered == 0) {
    zip_writer_free(zw);
    return http_send_error(conn, lang, 500, "未导入所选表，请先导入");
  }

  size_t zip_len = 0;
  const unsigned char *zip_buf = zip_writer_finalize(zw, &zip_len);

  struct MHD_Response *resp = MHD_create_response_from_buffer(zip_len, (void *)zip_buf, MHD_RESPMEM_MUST_COPY);
  MHD_add_response_header(resp, "Content-Type", "application/zip");
  MHD_add_response_header(resp, "Content-Disposition", "attachment; filename=\"qadmin.zip\"");
  MHD_add_response_header(resp, "Access-Control-Allow-Origin", "*");
  enum MHD_Result ret = MHD_queue_response(conn, 200, resp);
  MHD_destroy_response(resp);
  zip_writer_free(zw);
  return ret;
}

// ========== 路由分发 ==========
// 匹配 /tool/gen 路径则置 *matched=true。静态/前缀路由必须在参数路由(:tableId)之前判定
enum MHD_Result register_gen_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/tool/gen";
  size_t blen = strlen(base);
  int hit = strcmp(p, base) == 0 || strncmp(p, "/tool/gen/", 10) == 0;
  if (!hit) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 所有 gen 端点需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;  // "" | "/list" | "/db/list" | "/preview/x" | "/123" ...

  // PUT /tool/gen
  if (strcmp(m, "PUT") == 0 && rest[0] == '\0') return do_update(conn, ctx);
  // 静态 GET 路由
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return do_list(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/db/list") == 0) return do_db_list(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/batchGenCode") == 0) return do_batch_gen_code(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/importTable") == 0) return do_import(conn, ctx);
  // 前缀参数路由
  if (strcmp(m, "GET") == 0 && strncmp(rest, "/preview/", 9) == 0) return do_preview(conn, ctx, atol(rest + 9));
  if (strcmp(m, "GET") == 0 && strncmp(rest, "/genCode/", 9) == 0) return do_gen_code(conn, ctx, rest + 9);
  if (strcmp(m, "GET") == 0 && strncmp(rest, "/synchDb/", 9) == 0) return do_synch_db(conn, ctx, rest + 9);

  // 参数路由 /tool/gen/{id|ids}（无内层斜杠）
  if (rest[0] == '/' && rest[1] != '\0' && !strchr(rest + 1, '/')) {
    const char *id_str = rest + 1;
    if (strcmp(m, "GET") == 0) return do_get_info(conn, ctx, atol(id_str));
    if (strcmp(m, "DELETE") == 0) return do_delete(conn, ctx, id_str);
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

// 代码生成模板实现（gen_templates.h 落地）：纯函数，gen_table 行 + 列 → 各产物源码
// 产物：C 后端骨架 + Vue3 前端(index.vue + http_api.js) + 菜单 SQL
// 风格照 server_c 当前 modules/modules_biz 分层；单表 CRUD 完整，树表/子表/导入导出记 knownGap
#include "modules/tool/gen_templates.h"
#include "modules/tool/gen_util.h"

#include <cjson/cJSON.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// 安全拷贝（保证终止符）
static void cpy_local(char *dst, const char *src, int size) {
  snprintf(dst, size, "%s", src ? src : "");
}

// ---- 动态字符串构建器 ----
typedef struct { char *buf; size_t len; size_t cap; } sb_t;

static void sb_init(sb_t *s) { s->cap = 4096; s->len = 0; s->buf = malloc(s->cap); s->buf[0] = '\0'; }

static void sb_append(sb_t *s, const char *str) {
  size_t l = strlen(str);
  if (s->len + l + 1 > s->cap) {
    while (s->len + l + 1 > s->cap) s->cap *= 2;
    s->buf = realloc(s->buf, s->cap);
  }
  memcpy(s->buf + s->len, str, l);
  s->len += l;
  s->buf[s->len] = '\0';
}

// 追加一行（自动补换行）
static void sb_line(sb_t *s, const char *str) { sb_append(s, str); sb_append(s, "\n"); }

// printf 风格追加一行
static void sb_linef(sb_t *s, const char *fmt, ...) {
  char tmp[2048];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(tmp, sizeof(tmp), fmt, ap);
  va_end(ap);
  sb_line(s, tmp);
}

// 去单引号 + 换行（写入生成代码/SQL/模板前清洗，对齐 NestJS safe()）
static void safe(const char *in, char *out, int size) {
  int o = 0;
  for (int i = 0; in && in[i] && o < size - 1; i++) {
    if (in[i] == '\'' ) continue;
    out[o++] = (in[i] == '\n') ? ' ' : in[i];
  }
  out[o] = '\0';
}

// ---- 渲染上下文 ----
typedef struct {
  char class_name[256];
  char entity_var[256];     // className 首字母小写
  char business_name[256];
  char name_snake[256];
  char name_kebab[256];
  char module_name[64];
  char ui_base[320];
  char backend_dir[320];
  char db_include[320];
  char storage_key[320];
  char function_name[256];
  char route_path[320];     // module/business
  char perm[320];           // module:business
  const gen_column_t *pk;
  char pk_field[256];
  char pk_column[256];      // pk 的物理列名
} ctx_t;

static void snake_to_kebab(const char *src, char *out, int size) {
  int o = 0;
  for (int i = 0; src && src[i] && o < size - 1; i++) {
    out[o++] = src[i] == '_' ? '-' : src[i];
  }
  out[o] = '\0';
}

static void normalize_to_snake(const char *src, char *out, int size) {
  int o = 0;
  int prev_us = 1;
  for (int i = 0; src && src[i] && o < size - 1; i++) {
    unsigned char ch = (unsigned char)src[i];
    if (ch == '-' || ch == ' ' || ch == '/' || ch == '\\' || ch == '.') {
      if (!prev_us && o < size - 1) out[o++] = '_';
      prev_us = 1;
      continue;
    }
    if (ch == '_') {
      if (!prev_us && o < size - 1) out[o++] = '_';
      prev_us = 1;
      continue;
    }
    if (isupper(ch)) {
      if (o > 0 && !prev_us && o < size - 1) out[o++] = '_';
      out[o++] = (char)tolower(ch);
      prev_us = 0;
      continue;
    }
    out[o++] = (char)tolower(ch);
    prev_us = 0;
  }
  if (o > 0 && out[o - 1] == '_') o--;
  out[o] = '\0';
}

static void build_ctx(const gen_table_t *t, const gen_column_t *cols, int n, ctx_t *c) {
  memset(c, 0, sizeof(*c));
  char stripped[256];
  char raw_name[256];
  gen_strip_table_prefix(t->table_name, stripped, sizeof(stripped));
  if (t->class_name[0]) cpy_local(c->class_name, t->class_name, sizeof(c->class_name));
  else gen_to_pascal_case(stripped, c->class_name, sizeof(c->class_name));
  if (t->business_name[0]) cpy_local(c->business_name, t->business_name, sizeof(c->business_name));
  else gen_to_camel_case(stripped, c->business_name, sizeof(c->business_name));
  cpy_local(raw_name, t->business_name[0] ? t->business_name : stripped, sizeof(raw_name));
  normalize_to_snake(raw_name, c->name_snake, sizeof(c->name_snake));
  snake_to_kebab(c->name_snake, c->name_kebab, sizeof(c->name_kebab));
  cpy_local(c->module_name, t->module_name[0] ? t->module_name : "system", sizeof(c->module_name));
  if (t->function_name[0]) cpy_local(c->function_name, t->function_name, sizeof(c->function_name));
  else if (t->table_comment[0]) cpy_local(c->function_name, t->table_comment, sizeof(c->function_name));
  else cpy_local(c->function_name, c->class_name, sizeof(c->function_name));

  if (strcmp(c->module_name, "biz") == 0) {
    snprintf(c->ui_base, sizeof(c->ui_base), "biz/%s", c->name_snake);
    snprintf(c->backend_dir, sizeof(c->backend_dir), "src/modules_biz/%s", c->name_snake);
    snprintf(c->db_include, sizeof(c->db_include), "modules_biz/%s/db_%s.h", c->name_snake, c->name_snake);
    snprintf(c->storage_key, sizeof(c->storage_key), "biz:%s", c->name_snake);
    snprintf(c->route_path, sizeof(c->route_path), "%s", c->name_kebab);
    snprintf(c->perm, sizeof(c->perm), "biz:%s", c->name_kebab);
  } else {
    snprintf(c->ui_base, sizeof(c->ui_base), "%s/%s", c->module_name, c->name_snake);
    snprintf(c->backend_dir, sizeof(c->backend_dir), "src/modules/%s", c->module_name);
    snprintf(c->db_include, sizeof(c->db_include), "modules/%s/db_%s.h", c->module_name, c->name_snake);
    snprintf(c->storage_key, sizeof(c->storage_key), "%s:%s", c->module_name, c->name_snake);
    snprintf(c->route_path, sizeof(c->route_path), "%s/%s", c->module_name, c->name_kebab);
    snprintf(c->perm, sizeof(c->perm), "%s:%s", c->module_name, c->name_kebab);
  }

  c->entity_var[0] = '\0';
  if (c->class_name[0]) {
    snprintf(c->entity_var, sizeof(c->entity_var), "%s", c->class_name);
    c->entity_var[0] = (char)tolower((unsigned char)c->entity_var[0]);
  }

  // 主键：isPk=='1' 优先，否则首列
  c->pk = NULL;
  for (int i = 0; i < n; i++) if (strcmp(cols[i].is_pk, "1") == 0) { c->pk = &cols[i]; break; }
  if (!c->pk && n > 0) c->pk = &cols[0];
  if (c->pk) {
    cpy_local(c->pk_field, c->pk->java_field[0] ? c->pk->java_field : "id", sizeof(c->pk_field));
    cpy_local(c->pk_column, c->pk->column_name[0] ? c->pk->column_name : "id", sizeof(c->pk_column));
  } else {
    cpy_local(c->pk_field, "id", sizeof(c->pk_field));
    cpy_local(c->pk_column, "id", sizeof(c->pk_column));
  }
}

// 业务列：剔主键 + 基类列
static int is_biz_col(const gen_column_t *col) {
  return strcmp(col->is_pk, "1") != 0 && !gen_is_base_column(col->column_name);
}

// ========== C 后端：db_<biz>.h ==========
static char *render_db_header(const ctx_t *c, const gen_table_t *t, const gen_column_t *cols, int n) {
  (void)cols; (void)n;
  sb_t s; sb_init(&s);
  char fname_safe[256]; safe(c->function_name, fname_safe, sizeof(fname_safe));
  char up[256];
  for (int i = 0; c->name_snake[i] && i < 255; i++) {
    char ch = c->name_snake[i] == '-' ? '_' : c->name_snake[i];
    up[i] = (char)toupper((unsigned char)ch);
    up[i + 1] = '\0';
  }
  if (!c->name_snake[0]) up[0] = '\0';

  sb_linef(&s, "// %s CRUD 查询声明（db_%s.c 落地）", fname_safe, c->name_snake);
  sb_linef(&s, "// 由代码生成器产出，对应表 %s；风格照 server_c 当前模块目录", t->table_name);
  sb_linef(&s, "#ifndef QADMIN_DB_%s_H", up);
  sb_linef(&s, "#define QADMIN_DB_%s_H", up);
  sb_line(&s, "");
  sb_line(&s, "#include <stdbool.h>");
  sb_line(&s, "#include \"db_rbac.h\"  // db_result_t");
  sb_line(&s, "");
  sb_linef(&s, "// 列表分页（返回 { rows, total } data JSON，调用方 free）");
  sb_linef(&s, "char *db_%s_list_json(int page_num, int page_size);", c->name_snake);
  sb_linef(&s, "// 单条 findById（返回 data JSON，不存在返回 \"null\"，调用方 free）");
  sb_linef(&s, "char *db_%s_one_json(long %s);", c->name_snake, c->pk_field);
  sb_linef(&s, "// 新增/编辑（%s<=0 新增，否则编辑），body_json 为校验后的请求体", c->pk_field);
  sb_linef(&s, "db_result_t db_%s_add_or_update(const char *body_json, const char *cu_by);", c->name_snake);
  sb_linef(&s, "// 删除（硬删，IN(...) 一条 SQL）");
  sb_linef(&s, "db_result_t db_%s_delete(const long *ids, int count);", c->name_snake);
  sb_line(&s, "");
  sb_line(&s, "#endif");
  return s.buf;
}

// ========== C 后端：db_<biz>.c ==========
static char *render_db_impl(const ctx_t *c, const gen_table_t *t, const gen_column_t *cols, int n) {
  sb_t s; sb_init(&s);
  char fname_safe[256]; safe(c->function_name, fname_safe, sizeof(fname_safe));

  sb_linef(&s, "// %s CRUD 查询实现（db_%s.h 落地），对应表 %s", fname_safe, c->name_snake, t->table_name);
  sb_linef(&s, "// 由代码生成器产出；与 db.c 共用连接 + 锁（db_internal.h）；用户输入一律 db_escape 转义");
  sb_linef(&s, "#include \"%s\"", c->db_include);
  sb_line(&s, "#include \"common/db_internal.h\"");
  sb_line(&s, "");
  sb_line(&s, "#include <mysql/mysql.h>");
  sb_line(&s, "#include <cjson/cJSON.h>");
  sb_line(&s, "#include <stdio.h>");
  sb_line(&s, "#include <stdlib.h>");
  sb_line(&s, "#include <string.h>");
  sb_line(&s, "#include <time.h>");
  sb_line(&s, "");
  sb_line(&s, "static MYSQL_RES *q(const char *sql) {");
  sb_line(&s, "  MYSQL *cn = db_conn();");
  sb_linef(&s, "  if (mysql_query(cn, sql) != 0) { fprintf(stderr, \"[db_%s] %%s\\n\", mysql_error(cn)); return NULL; }", c->name_snake);
  sb_line(&s, "  return mysql_store_result(cn);");
  sb_line(&s, "}");
  sb_line(&s, "static int exec_sql(const char *sql) {");
  sb_line(&s, "  MYSQL *cn = db_conn();");
  sb_linef(&s, "  if (mysql_query(cn, sql) != 0) { fprintf(stderr, \"[db_%s] %%s\\n\", mysql_error(cn)); return -1; }", c->name_snake);
  sb_line(&s, "  return (int)mysql_affected_rows(cn);");
  sb_line(&s, "}");
  sb_line(&s, "static void utc_now(char *out, int size) {");
  sb_line(&s, "  time_t tv = time(NULL); struct tm tmv; gmtime_r(&tv, &tmv);");
  sb_line(&s, "  strftime(out, size, \"%Y-%m-%d %H:%M:%S\", &tmv);");
  sb_line(&s, "}");
  sb_line(&s, "");

  // list
  sb_linef(&s, "char *db_%s_list_json(int page_num, int page_size) {", c->name_snake);
  sb_line(&s, "  long total = 0;");
  sb_line(&s, "  db_lock();");
  sb_linef(&s, "  MYSQL_RES *cres = q(\"SELECT COUNT(*) FROM %s\");", t->table_name);
  sb_line(&s, "  if (cres) { MYSQL_ROW r = mysql_fetch_row(cres); if (r && r[0]) total = atol(r[0]); mysql_free_result(cres); }");
  sb_line(&s, "  int pn = page_num > 0 ? page_num : 1; int ps = page_size > 0 ? page_size : 10; int skip = (pn - 1) * ps;");
  sb_line(&s, "  char sql[1024];");
  // select 列 = pk + isList 业务列
  {
    sb_t cols_sb; sb_init(&cols_sb);
    sb_append(&cols_sb, c->pk_column);
    for (int i = 0; i < n; i++)
      if (strcmp(cols[i].is_list, "1") == 0 && is_biz_col(&cols[i])) { sb_append(&cols_sb, ", "); sb_append(&cols_sb, cols[i].column_name); }
    sb_linef(&s, "  snprintf(sql, sizeof(sql), \"SELECT %s FROM %s ORDER BY %s DESC LIMIT %%d, %%d\", skip, ps);",
             cols_sb.buf, t->table_name, c->pk_column);
    free(cols_sb.buf);
  }
  sb_line(&s, "  cJSON *rows = cJSON_CreateArray();");
  sb_line(&s, "  MYSQL_RES *res = q(sql);");
  sb_line(&s, "  if (res) {");
  sb_line(&s, "    MYSQL_ROW row;");
  sb_line(&s, "    while ((row = mysql_fetch_row(res)) != NULL) {");
  sb_line(&s, "      cJSON *o = cJSON_CreateObject();");
  {
    int idx = 0;
    sb_linef(&s, "      cJSON_AddNumberToObject(o, \"%s\", row[%d] ? (double)atol(row[%d]) : 0);", c->pk_field, idx, idx);
    idx++;
    for (int i = 0; i < n; i++) {
      if (strcmp(cols[i].is_list, "1") != 0 || !is_biz_col(&cols[i])) continue;
      const char *ts = gen_java_to_ts_type(cols[i].java_type);
      if (strcmp(ts, "number") == 0)
        sb_linef(&s, "      cJSON_AddNumberToObject(o, \"%s\", row[%d] ? (double)atof(row[%d]) : 0);", cols[i].java_field, idx, idx);
      else
        sb_linef(&s, "      cJSON_AddStringToObject(o, \"%s\", row[%d] ? row[%d] : \"\");", cols[i].java_field, idx, idx);
      idx++;
    }
  }
  sb_line(&s, "      cJSON_AddItemToArray(rows, o);");
  sb_line(&s, "    }");
  sb_line(&s, "    mysql_free_result(res);");
  sb_line(&s, "  }");
  sb_line(&s, "  db_unlock();");
  sb_line(&s, "  cJSON *data = cJSON_CreateObject();");
  sb_line(&s, "  cJSON_AddItemToObject(data, \"rows\", rows);");
  sb_line(&s, "  cJSON_AddNumberToObject(data, \"total\", (double)total);");
  sb_line(&s, "  char *out = cJSON_PrintUnformatted(data); cJSON_Delete(data); return out;");
  sb_line(&s, "}");
  sb_line(&s, "");

  // one
  sb_linef(&s, "char *db_%s_one_json(long %s) {", c->name_snake, c->pk_field);
  sb_line(&s, "  char sql[1024]; db_lock();");
  {
    sb_t cols_sb; sb_init(&cols_sb);
    sb_append(&cols_sb, c->pk_column);
    for (int i = 0; i < n; i++) if (is_biz_col(&cols[i])) { sb_append(&cols_sb, ", "); sb_append(&cols_sb, cols[i].column_name); }
    sb_linef(&s, "  snprintf(sql, sizeof(sql), \"SELECT %s FROM %s WHERE %s=%%ld LIMIT 1\", %s);",
             cols_sb.buf, t->table_name, c->pk_column, c->pk_field);
    free(cols_sb.buf);
  }
  sb_line(&s, "  cJSON *o = NULL; MYSQL_RES *res = q(sql);");
  sb_line(&s, "  if (res) { MYSQL_ROW row = mysql_fetch_row(res);");
  sb_line(&s, "    if (row) {");
  sb_line(&s, "      o = cJSON_CreateObject();");
  {
    int idx = 0;
    sb_linef(&s, "      cJSON_AddNumberToObject(o, \"%s\", row[%d] ? (double)atol(row[%d]) : 0);", c->pk_field, idx, idx);
    idx++;
    for (int i = 0; i < n; i++) {
      if (!is_biz_col(&cols[i])) continue;
      const char *ts = gen_java_to_ts_type(cols[i].java_type);
      if (strcmp(ts, "number") == 0)
        sb_linef(&s, "      cJSON_AddNumberToObject(o, \"%s\", row[%d] ? (double)atof(row[%d]) : 0);", cols[i].java_field, idx, idx);
      else
        sb_linef(&s, "      cJSON_AddStringToObject(o, \"%s\", row[%d] ? row[%d] : \"\");", cols[i].java_field, idx, idx);
      idx++;
    }
  }
  sb_line(&s, "    }");
  sb_line(&s, "    mysql_free_result(res); }");
  sb_line(&s, "  db_unlock();");
  sb_line(&s, "  if (!o) return strdup(\"null\");");
  sb_line(&s, "  char *out = cJSON_PrintUnformatted(o); cJSON_Delete(o); return out;");
  sb_line(&s, "}");
  sb_line(&s, "");

  // add_or_update
  sb_linef(&s, "db_result_t db_%s_add_or_update(const char *body_json, const char *cu_by) {", c->name_snake);
  sb_line(&s, "  db_result_t out = { 0 };");
  sb_line(&s, "  cJSON *body = body_json ? cJSON_Parse(body_json) : NULL;");
  sb_line(&s, "  if (!body) { snprintf(out.err, sizeof(out.err), \"参数校验失败\"); return out; }");
  sb_linef(&s, "  cJSON *pkit = cJSON_GetObjectItem(body, \"%s\");", c->pk_field);
  sb_line(&s, "  long pk = cJSON_IsNumber(pkit) ? (long)pkit->valuedouble : 0;");
  sb_line(&s, "  char now[32]; utc_now(now, sizeof(now));");
  sb_line(&s, "  char by_esc[128]; db_lock(); db_escape(by_esc, cu_by ? cu_by : \"\");");
  // 取写入业务列
  sb_line(&s, "  // 业务字段从 body 取值并转义");
  {
    for (int i = 0; i < n; i++) {
      if (!is_biz_col(&cols[i])) continue;
      if (strcmp(cols[i].is_insert, "1") != 0 && strcmp(cols[i].is_edit, "1") != 0) continue;
      const char *ts = gen_java_to_ts_type(cols[i].java_type);
      const char *jf = cols[i].java_field;
      if (strcmp(ts, "number") == 0) {
        sb_linef(&s, "  cJSON *it_%s = cJSON_GetObjectItem(body, \"%s\");", jf, jf);
        sb_linef(&s, "  long v_%s = cJSON_IsNumber(it_%s) ? (long)it_%s->valuedouble : 0;", jf, jf, jf);
      } else {
        sb_linef(&s, "  cJSON *it_%s = cJSON_GetObjectItem(body, \"%s\");", jf, jf);
        sb_linef(&s, "  char e_%s[2048]; db_escape(e_%s, (cJSON_IsString(it_%s) && it_%s->valuestring) ? it_%s->valuestring : \"\");", jf, jf, jf, jf, jf);
      }
    }
  }
  sb_line(&s, "  char sql[4096];");
  sb_line(&s, "  if (pk > 0) {");
  // UPDATE：以 update_by/update_time 起头，业务列以 ", col=val" 前缀追加（空列集也合法）
  {
    sb_t set; sb_init(&set);
    sb_t args; sb_init(&args);
    for (int i = 0; i < n; i++) {
      if (!is_biz_col(&cols[i])) continue;
      if (strcmp(cols[i].is_edit, "1") != 0 && strcmp(cols[i].is_insert, "1") != 0) continue;
      const char *ts = gen_java_to_ts_type(cols[i].java_type);
      const char *cn = cols[i].column_name;
      const char *jf = cols[i].java_field;
      char frag[128];
      if (strcmp(ts, "number") == 0) {
        snprintf(frag, sizeof(frag), ", %s=%%ld", cn);
        sb_append(&args, ", v_"); sb_append(&args, jf);
      } else {
        snprintf(frag, sizeof(frag), ", %s='%%s'", cn);
        sb_append(&args, ", e_"); sb_append(&args, jf);
      }
      sb_append(&set, frag);
    }
    sb_linef(&s, "    snprintf(sql, sizeof(sql), \"UPDATE %s SET update_by='%%s', update_time='%%s'%s WHERE %s=%%ld\", by_esc, now%s, pk);",
             t->table_name, set.buf, c->pk_column, args.buf);
    free(set.buf); free(args.buf);
  }
  sb_line(&s, "    if (exec_sql(sql) < 0) { snprintf(out.err, sizeof(out.err), \"更新失败\"); db_unlock(); cJSON_Delete(body); return out; }");
  sb_line(&s, "    out.affected = pk;");
  sb_line(&s, "  } else {");
  // INSERT
  {
    sb_t collist; sb_init(&collist);
    sb_t vallist; sb_init(&vallist);
    sb_t args; sb_init(&args);
    for (int i = 0; i < n; i++) {
      if (!is_biz_col(&cols[i])) continue;
      if (strcmp(cols[i].is_insert, "1") != 0 && strcmp(cols[i].is_edit, "1") != 0) continue;
      const char *ts = gen_java_to_ts_type(cols[i].java_type);
      const char *cn = cols[i].column_name;
      const char *jf = cols[i].java_field;
      sb_append(&collist, cn); sb_append(&collist, ", ");
      if (strcmp(ts, "number") == 0) { sb_append(&vallist, "%ld, "); sb_append(&args, ", v_"); sb_append(&args, jf); }
      else { sb_append(&vallist, "'%s', "); sb_append(&args, ", e_"); sb_append(&args, jf); }
    }
    sb_linef(&s, "    snprintf(sql, sizeof(sql), \"INSERT INTO %s (%screate_by, update_by, create_time, update_time) "
                 "VALUES (%s'%%s', '%%s', '%%s', '%%s')\"%s, by_esc, by_esc, now, now);",
             t->table_name, collist.buf, vallist.buf, args.buf);
    free(collist.buf); free(vallist.buf); free(args.buf);
  }
  sb_line(&s, "    if (exec_sql(sql) < 0) { snprintf(out.err, sizeof(out.err), \"新增失败\"); db_unlock(); cJSON_Delete(body); return out; }");
  sb_line(&s, "    out.affected = (long)mysql_insert_id(db_conn());");
  sb_line(&s, "  }");
  sb_line(&s, "  db_unlock(); cJSON_Delete(body); out.ok = true; return out;");
  sb_line(&s, "}");
  sb_line(&s, "");

  // delete
  sb_linef(&s, "db_result_t db_%s_delete(const long *ids, int count) {", c->name_snake);
  sb_line(&s, "  db_result_t out = { 0 };");
  sb_line(&s, "  if (count <= 0) { out.ok = true; return out; }");
  sb_line(&s, "  char in[4096]; int off = snprintf(in, sizeof(in), \"(\");");
  sb_line(&s, "  for (int i = 0; i < count; i++) off += snprintf(in + off, sizeof(in) - off, \"%s%ld\", i ? \",\" : \"\", ids[i]);");
  sb_line(&s, "  snprintf(in + off, sizeof(in) - off, \")\");");
  sb_line(&s, "  char sql[4300]; db_lock();");
  sb_linef(&s, "  snprintf(sql, sizeof(sql), \"DELETE FROM %s WHERE %s IN %%s\", in);", t->table_name, c->pk_column);
  sb_line(&s, "  int aff = exec_sql(sql); db_unlock();");
  sb_line(&s, "  if (aff < 0) { snprintf(out.err, sizeof(out.err), \"删除失败\"); return out; }");
  sb_line(&s, "  out.ok = true; out.affected = aff; return out;");
  sb_line(&s, "}");
  return s.buf;
}

// ========== C 后端：handler 源文件 ==========
static char *render_handler(const ctx_t *c, const gen_table_t *t, const gen_column_t *cols, int n) {
  (void)cols; (void)n;
  sb_t s; sb_init(&s);
  char fname_safe[256]; safe(c->function_name, fname_safe, sizeof(fname_safe));
  size_t base_len = strlen("/") + strlen(c->route_path);

  sb_linef(&s, "// %s 端点（CRUD）。由代码生成器产出，对应表 %s", fname_safe, t->table_name);
  sb_linef(&s, "// 风格照 server_c 当前模块端点文件：先 auth_guard 注入 auth_user_id，再 authz_require 判权限串");
  sb_linef(&s, "// 路由经 register_%s_routes 接入 router.c", c->name_snake);
  sb_line(&s, "#include \"handlers.h\"");
  sb_line(&s, "#include \"common/authz.h\"");
  sb_linef(&s, "#include \"%s\"", c->db_include);
  sb_line(&s, "#include \"common/http.h\"");
  sb_line(&s, "");
  sb_line(&s, "#include <microhttpd.h>");
  sb_line(&s, "#include <cjson/cJSON.h>");
  sb_line(&s, "#include <stdbool.h>");
  sb_line(&s, "#include <stdlib.h>");
  sb_line(&s, "#include <string.h>");
  sb_line(&s, "");
  sb_line(&s, "static const char *q(struct MHD_Connection *conn, const char *key) {");
  sb_line(&s, "  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);");
  sb_line(&s, "}");
  sb_line(&s, "static int parse_id_list(const char *str, long *out, int max) {");
  sb_line(&s, "  int cnt = 0; if (!str) return 0; const char *p = str;");
  sb_line(&s, "  while (*p && cnt < max) { char *end; long v = strtol(p, &end, 10); if (end == p) break; out[cnt++] = v; p = end; while (*p == ',') p++; }");
  sb_line(&s, "  return cnt;");
  sb_line(&s, "}");
  sb_line(&s, "");

  // list
  sb_line(&s, "static enum MHD_Result do_list(struct MHD_Connection *conn, http_ctx_t *ctx) {");
  sb_line(&s, "  const char *lang = ctx->accept_language;");
  sb_linef(&s, "  const char *perm = \"%s:query\";", c->perm);
  sb_line(&s, "  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);");
  sb_line(&s, "  if (err) return http_send_biz_error(conn, lang, err);");
  sb_line(&s, "  int page_num = q(conn, \"pageNum\") ? atoi(q(conn, \"pageNum\")) : 1;");
  sb_line(&s, "  int page_size = q(conn, \"pageSize\") ? atoi(q(conn, \"pageSize\")) : 10;");
  sb_linef(&s, "  char *data = db_%s_list_json(page_num, page_size);", c->name_snake);
  sb_line(&s, "  enum MHD_Result ret = http_send_ok(conn, lang, data); free(data); return ret;");
  sb_line(&s, "}");
  sb_line(&s, "");

  // one
  sb_linef(&s, "static enum MHD_Result do_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {");
  sb_line(&s, "  const char *lang = ctx->accept_language;");
  sb_linef(&s, "  const char *perm = \"%s:query\";", c->perm);
  sb_line(&s, "  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);");
  sb_line(&s, "  if (err) return http_send_biz_error(conn, lang, err);");
  sb_linef(&s, "  char *data = db_%s_one_json(id);", c->name_snake);
  sb_line(&s, "  enum MHD_Result ret = http_send_ok(conn, lang, data); free(data); return ret;");
  sb_line(&s, "}");
  sb_line(&s, "");

  // add
  sb_line(&s, "static enum MHD_Result do_add(struct MHD_Connection *conn, http_ctx_t *ctx) {");
  sb_line(&s, "  const char *lang = ctx->accept_language;");
  sb_linef(&s, "  const char *perm = \"%s:add\";", c->perm);
  sb_line(&s, "  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);");
  sb_line(&s, "  if (err) return http_send_biz_error(conn, lang, err);");
  sb_line(&s, "  char user_name[64]; authz_current_user_name(ctx, user_name, sizeof(user_name));");
  sb_linef(&s, "  db_result_t r = db_%s_add_or_update(ctx->body, user_name);", c->name_snake);
  sb_line(&s, "  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);");
  sb_line(&s, "  return http_send_ok(conn, lang, NULL);");
  sb_line(&s, "}");
  sb_line(&s, "");

  // update
  sb_line(&s, "static enum MHD_Result do_update(struct MHD_Connection *conn, http_ctx_t *ctx) {");
  sb_line(&s, "  const char *lang = ctx->accept_language;");
  sb_linef(&s, "  const char *perm = \"%s:edit\";", c->perm);
  sb_line(&s, "  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);");
  sb_line(&s, "  if (err) return http_send_biz_error(conn, lang, err);");
  sb_line(&s, "  char user_name[64]; authz_current_user_name(ctx, user_name, sizeof(user_name));");
  sb_linef(&s, "  db_result_t r = db_%s_add_or_update(ctx->body, user_name);", c->name_snake);
  sb_line(&s, "  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);");
  sb_line(&s, "  return http_send_ok(conn, lang, NULL);");
  sb_line(&s, "}");
  sb_line(&s, "");

  // delete
  sb_line(&s, "static enum MHD_Result do_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {");
  sb_line(&s, "  const char *lang = ctx->accept_language;");
  sb_linef(&s, "  const char *perm = \"%s:remove\";", c->perm);
  sb_line(&s, "  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);");
  sb_line(&s, "  if (err) return http_send_biz_error(conn, lang, err);");
  sb_line(&s, "  long ids[256]; int cnt = parse_id_list(ids_str, ids, 256);");
  sb_line(&s, "  if (cnt <= 0) return http_send_biz_error(conn, lang, \"VALIDATION_FAILED\");");
  sb_linef(&s, "  db_result_t r = db_%s_delete(ids, cnt);", c->name_snake);
  sb_line(&s, "  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);");
  sb_line(&s, "  return http_send_ok(conn, lang, NULL);");
  sb_line(&s, "}");
  sb_line(&s, "");

  // register
  sb_linef(&s, "enum MHD_Result register_%s_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {", c->name_snake);
  sb_line(&s, "  const char *m = ctx->method; const char *p = ctx->path; *matched = false;");
  sb_linef(&s, "  const char *base = \"/%s\";", c->route_path);
  sb_linef(&s, "  size_t blen = %zu;", base_len);
  sb_linef(&s, "  int hit = strcmp(p, base) == 0 || strncmp(p, \"/%s/\", blen + 1) == 0;", c->route_path);
  sb_line(&s, "  if (!hit) return MHD_NO;");
  sb_line(&s, "  *matched = true;");
  sb_line(&s, "  const char *lang = ctx->accept_language;");
  sb_line(&s, "  const char *gerr = auth_guard(ctx);");
  sb_line(&s, "  if (gerr) return http_send_biz_error(conn, lang, gerr);");
  sb_line(&s, "  const char *rest = p + blen;");
  sb_line(&s, "  if (strcmp(m, \"GET\") == 0 && strcmp(rest, \"/list\") == 0) return do_list(conn, ctx);");
  sb_line(&s, "  if (strcmp(m, \"POST\") == 0 && rest[0] == '\\0') return do_add(conn, ctx);");
  sb_line(&s, "  if (strcmp(m, \"PUT\") == 0 && rest[0] == '\\0') return do_update(conn, ctx);");
  sb_line(&s, "  if (rest[0] == '/' && rest[1] != '\\0' && !strchr(rest + 1, '/')) {");
  sb_line(&s, "    const char *id_str = rest + 1;");
  sb_line(&s, "    if (strcmp(m, \"GET\") == 0) return do_one(conn, ctx, atol(id_str));");
  sb_line(&s, "    if (strcmp(m, \"DELETE\") == 0) return do_delete(conn, ctx, id_str);");
  sb_line(&s, "  }");
  sb_line(&s, "  return http_send_biz_error(conn, lang, \"NOT_FOUND\");");
  sb_line(&s, "}");
  return s.buf;
}

// ========== 前端 http_api.js（对齐当前 qadmin admin UI 请求封装）==========
static char *render_api(const ctx_t *c) {
  sb_t s; sb_init(&s);
  const char *C = c->class_name;
  char fname_safe[256]; safe(c->function_name, fname_safe, sizeof(fname_safe));
  sb_line(&s, "import request from '@/admin/libs/request.js'");
  sb_line(&s, "");
  sb_linef(&s, "// %s", fname_safe);
  sb_linef(&s, "export const list%sApi = (params) => request({ url: '/%s/list', method: 'GET', params })", C, c->route_path);
  sb_linef(&s, "export const get%sApi = (id) => request({ url: `/%s/${id}`, method: 'GET' })", C, c->route_path);
  sb_linef(&s, "export const create%sApi = (data) => request({ url: '/%s', method: 'POST', data })", C, c->route_path);
  sb_linef(&s, "export const update%sApi = (data) => request({ url: '/%s', method: 'PUT', data })", C, c->route_path);
  sb_linef(&s, "export const delete%sApi = (ids) => request({ url: `/%s/${ids}`, method: 'DELETE' })", C, c->route_path);
  return s.buf;
}

// ========== 前端 Vue 页面（Element Plus + script setup）==========
static char *render_vue(const ctx_t *c, const gen_column_t *cols, int n) {
  sb_t s; sb_init(&s);
  const char *C = c->class_name;
  char fname_safe[256]; safe(c->function_name, fname_safe, sizeof(fname_safe));

  sb_line(&s, "<template>");
  sb_line(&s, "  <div class=\"app-container\">");
  sb_line(&s, "    <el-form :model=\"queryParams\" ref=\"queryRef\" :inline=\"true\" v-show=\"showSearch\">");
  for (int i = 0; i < n; i++) {
    if (strcmp(cols[i].is_query, "1") != 0 || strcmp(cols[i].is_pk, "1") == 0) continue;
    char cc[512]; safe(cols[i].column_comment, cc, sizeof(cc));
    sb_linef(&s, "      <el-form-item label=\"%s\" prop=\"%s\">", cc, cols[i].java_field);
    sb_linef(&s, "        <el-input v-model=\"queryParams.%s\" placeholder=\"请输入%s\" clearable @keyup.enter=\"handleQuery\" />", cols[i].java_field, cc);
    sb_line(&s, "      </el-form-item>");
  }
  sb_line(&s, "      <el-form-item>");
  sb_line(&s, "        <el-button type=\"primary\" icon=\"Search\" @click=\"handleQuery\">搜索</el-button>");
  sb_line(&s, "        <el-button icon=\"Refresh\" @click=\"resetQuery\">重置</el-button>");
  sb_line(&s, "      </el-form-item>");
  sb_line(&s, "    </el-form>");
  sb_line(&s, "    <el-row :gutter=\"10\" class=\"mb8\">");
  sb_linef(&s, "      <el-col :span=\"1.5\"><el-button type=\"primary\" plain icon=\"Plus\" @click=\"handleAdd\" v-if=\"hasPermiOr(['%s:add'])\">新增</el-button></el-col>", c->perm);
  sb_linef(&s, "      <el-col :span=\"1.5\"><el-button type=\"danger\" plain icon=\"Delete\" :disabled=\"!ids.length\" @click=\"handleDelete()\" v-if=\"hasPermiOr(['%s:remove'])\">删除</el-button></el-col>", c->perm);
  sb_line(&s, "    </el-row>");
  sb_line(&s, "    <el-table v-loading=\"loading\" :data=\"list\" @selection-change=\"handleSelectionChange\">");
  sb_line(&s, "      <el-table-column type=\"selection\" width=\"55\" align=\"center\" />");
  for (int i = 0; i < n; i++) {
    if (strcmp(cols[i].is_list, "1") != 0 || strcmp(cols[i].is_pk, "1") == 0) continue;
    char cc[512]; safe(cols[i].column_comment, cc, sizeof(cc));
    sb_linef(&s, "      <el-table-column label=\"%s\" align=\"center\" prop=\"%s\" />", cc, cols[i].java_field);
  }
  sb_line(&s, "      <el-table-column label=\"操作\" align=\"center\" width=\"160\">");
  sb_line(&s, "        <template #default=\"scope\">");
  sb_linef(&s, "          <el-button link type=\"primary\" icon=\"Edit\" @click=\"handleUpdate(scope.row)\" v-if=\"hasPermiOr(['%s:edit'])\">修改</el-button>", c->perm);
  sb_linef(&s, "          <el-button link type=\"primary\" icon=\"Delete\" @click=\"handleDelete(scope.row)\" v-if=\"hasPermiOr(['%s:remove'])\">删除</el-button>", c->perm);
  sb_line(&s, "        </template>");
  sb_line(&s, "      </el-table-column>");
  sb_line(&s, "    </el-table>");
  sb_linef(&s, "    <pagination v-show=\"total > 0\" :total=\"total\" v-model:page=\"queryParams.pageNum\" v-model:limit=\"queryParams.pageSize\" storage-key=\"%s\" @pagination=\"getList\" />", c->storage_key);
  sb_line(&s, "    <el-dialog :title=\"title\" v-model=\"open\" width=\"500px\" append-to-body>");
  sb_line(&s, "      <el-form ref=\"formRef\" :model=\"form\" :rules=\"rules\" label-width=\"100px\">");
  for (int i = 0; i < n; i++) {
    if ((strcmp(cols[i].is_insert, "1") != 0 && strcmp(cols[i].is_edit, "1") != 0) || strcmp(cols[i].is_pk, "1") == 0) continue;
    char cc[512]; safe(cols[i].column_comment, cc, sizeof(cc));
    sb_linef(&s, "        <el-form-item label=\"%s\" prop=\"%s\">", cc, cols[i].java_field);
    if (strcmp(cols[i].html_type, "textarea") == 0)
      sb_linef(&s, "          <el-input v-model=\"form.%s\" type=\"textarea\" placeholder=\"请输入%s\" />", cols[i].java_field, cc);
    else
      sb_linef(&s, "          <el-input v-model=\"form.%s\" placeholder=\"请输入%s\" />", cols[i].java_field, cc);
    sb_line(&s, "        </el-form-item>");
  }
  sb_line(&s, "      </el-form>");
  sb_line(&s, "      <template #footer>");
  sb_line(&s, "        <el-button type=\"primary\" @click=\"submitForm\">确 定</el-button>");
  sb_line(&s, "        <el-button @click=\"cancel\">取 消</el-button>");
  sb_line(&s, "      </template>");
  sb_line(&s, "    </el-dialog>");
  sb_line(&s, "  </div>");
  sb_line(&s, "</template>");
  sb_line(&s, "");
  sb_line(&s, "<script setup>");
  sb_line(&s, "import { hasPermiOr } from '@/admin/libs/permission.js'");
  sb_line(&s, "import * as modal from '@/admin/libs/modal.js'");
  sb_line(&s, "import * as pagePref from '@/admin/libs/page_pref.js'");
  sb_linef(&s, "import * as httpApis from './http_api.js'");
  sb_line(&s, "");
  sb_line(&s, "const { proxy } = getCurrentInstance()");
  sb_line(&s, "const list = ref([])");
  sb_line(&s, "const open = ref(false)");
  sb_line(&s, "const loading = ref(true)");
  sb_line(&s, "const showSearch = ref(true)");
  sb_line(&s, "const ids = ref([])");
  sb_line(&s, "const total = ref(0)");
  sb_line(&s, "const title = ref('')");
  {
    sb_t qinit; sb_init(&qinit);
    int first = 1;
    for (int i = 0; i < n; i++) {
      if (strcmp(cols[i].is_query, "1") != 0 || strcmp(cols[i].is_pk, "1") == 0) continue;
      if (!first) sb_append(&qinit, ", ");
      sb_append(&qinit, cols[i].java_field); sb_append(&qinit, ": undefined");
      first = 0;
    }
    if (qinit.len)
      sb_linef(&s, "const queryParams = ref({ pageNum: 1, pageSize: pagePref.initPageSize('%s', 10), %s })", c->storage_key, qinit.buf);
    else
      sb_linef(&s, "const queryParams = ref({ pageNum: 1, pageSize: pagePref.initPageSize('%s', 10) })", c->storage_key);
    free(qinit.buf);
  }
  sb_line(&s, "const form = ref({})");
  sb_line(&s, "const formRef = ref()");
  sb_line(&s, "const queryRef = ref()");
  sb_line(&s, "const rules = {}");
  sb_line(&s, "");
  sb_line(&s, "const getList = () => {");
  sb_line(&s, "  loading.value = true");
  sb_linef(&s, "  httpApis.list%sApi(queryParams.value).then((response) => {", C);
  sb_line(&s, "    list.value = response.data.rows");
  sb_line(&s, "    total.value = response.data.total");
  sb_line(&s, "    loading.value = false");
  sb_line(&s, "  })");
  sb_line(&s, "}");
  sb_line(&s, "const handleQuery = () => { queryParams.value.pageNum = 1; getList() }");
  sb_line(&s, "const resetQuery = () => { proxy.resetForm(\"queryRef\"); handleQuery() }");
  sb_linef(&s, "const handleSelectionChange = (selection) => { ids.value = selection.map((item) => item.%s) }", c->pk_field);
  sb_line(&s, "const reset = () => { form.value = {}; proxy.resetForm(\"formRef\") }");
  sb_line(&s, "const cancel = () => { open.value = false; reset() }");
  sb_linef(&s, "const handleAdd = () => { reset(); open.value = true; title.value = \"新增%s\" }", fname_safe);
  sb_line(&s, "const handleUpdate = (row) => {");
  sb_line(&s, "  reset()");
  sb_linef(&s, "  httpApis.get%sApi(row.%s).then((response) => { form.value = response.data; open.value = true; title.value = \"修改%s\" })", C, c->pk_field, fname_safe);
  sb_line(&s, "}");
  sb_line(&s, "const submitForm = () => {");
  sb_line(&s, "  formRef.value.validate((valid) => {");
  sb_line(&s, "    if (!valid) return");
  sb_linef(&s, "    const action = form.value.%s ? httpApis.update%sApi : httpApis.create%sApi", c->pk_field, C, C);
  sb_line(&s, "    action(form.value).then(() => {");
  sb_linef(&s, "      modal.msgSuccess(form.value.%s ? \"修改成功\" : \"新增成功\")", c->pk_field);
  sb_line(&s, "      open.value = false");
  sb_line(&s, "      getList()");
  sb_line(&s, "    })");
  sb_line(&s, "  })");
  sb_line(&s, "}");
  sb_line(&s, "const handleDelete = async (row) => {");
  sb_linef(&s, "  const delIds = row ? [row.%s] : ids.value", c->pk_field);
  sb_linef(&s, "  try { await modal.confirm(\"确认删除选中的%s？\") } catch { return }", fname_safe);
  sb_linef(&s, "  await httpApis.delete%sApi(delIds.join(\",\"))", C);
  sb_line(&s, "  getList()");
  sb_line(&s, "  modal.msgSuccess(\"删除成功\")");
  sb_line(&s, "}");
  sb_line(&s, "");
  sb_line(&s, "getList()");
  sb_line(&s, "</script>");
  return s.buf;
}

// ========== 菜单 SQL ==========
static char *render_sql(const ctx_t *c, const gen_table_t *t) {
  sb_t s; sb_init(&s);
  long parent = t->parent_menu_id >= 0 ? t->parent_menu_id : 0;
  char fname_safe[256]; safe(c->function_name, fname_safe, sizeof(fname_safe));
  sb_linef(&s, "-- %s 菜单与按钮权限（菜单ID 请按本项目实际取值调整，避免冲突）", fname_safe);
  sb_line(&s, "-- 目录/菜单(C)：path 用业务名，component 指向 views 下页面");
  sb_line(&s, "INSERT INTO `sys_menu` (`menu_name`, `parent_menu_id`, `order_num`, `path`, `component`, `menu_type`, `perms`, `icon`)");
  sb_linef(&s, "VALUES ('%s', %ld, 1, '%s', '%s/index', 'C', '%s:list', '#');", fname_safe, parent, c->name_kebab, c->ui_base, c->perm);
  sb_line(&s, "-- 按钮权限(F)：parent_menu_id 改成上面新建菜单的 menu_id");
  sb_line(&s, "-- INSERT INTO `sys_menu` (`menu_name`,`parent_menu_id`,`order_num`,`menu_type`,`perms`) VALUES");
  sb_linef(&s, "--   ('%s查询', @menuId, 1, 'F', '%s:query'),", fname_safe, c->perm);
  sb_linef(&s, "--   ('%s新增', @menuId, 2, 'F', '%s:add'),", fname_safe, c->perm);
  sb_linef(&s, "--   ('%s修改', @menuId, 3, 'F', '%s:edit'),", fname_safe, c->perm);
  sb_linef(&s, "--   ('%s删除', @menuId, 4, 'F', '%s:remove');", fname_safe, c->perm);
  return s.buf;
}

// ========== 汇总 ==========
char *gen_render_all_json(const gen_table_t *table, const gen_column_t *columns, int n_cols) {
  ctx_t c;
  build_ctx(table, columns, n_cols, &c);

  cJSON *root = cJSON_CreateObject();
  char path[600];

  // C 后端：db 层 + handler（可整文件拷入 server_c/src/...）
  char *db_h = render_db_header(&c, table, columns, n_cols);
  snprintf(path, sizeof(path), "server_c/%s/db_%s.h", c.backend_dir, c.name_snake);
  cJSON_AddStringToObject(root, path, db_h);
  free(db_h);

  char *db_c = render_db_impl(&c, table, columns, n_cols);
  snprintf(path, sizeof(path), "server_c/%s/db_%s.c", c.backend_dir, c.name_snake);
  cJSON_AddStringToObject(root, path, db_c);
  free(db_c);

  char *hdl = render_handler(&c, table, columns, n_cols);
  snprintf(path, sizeof(path), "server_c/%s/%s.c", c.backend_dir, c.name_snake);
  cJSON_AddStringToObject(root, path, hdl);
  free(hdl);

  // 前端
  char *vue = render_vue(&c, columns, n_cols);
  snprintf(path, sizeof(path), "ui/views/%s/index.vue", c.ui_base);
  cJSON_AddStringToObject(root, path, vue);
  free(vue);

  char *api = render_api(&c);
  snprintf(path, sizeof(path), "ui/views/%s/http_api.js", c.ui_base);
  cJSON_AddStringToObject(root, path, api);
  free(api);

  // 菜单 SQL
  char *sql = render_sql(&c, table);
  snprintf(path, sizeof(path), "sql/%s_menu.sql", c.name_snake);
  cJSON_AddStringToObject(root, path, sql);
  free(sql);

  char *out = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  return out;
}

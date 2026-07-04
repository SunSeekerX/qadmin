// 代码生成元数据 DB 层实现（db_gen.h 落地）
// 逐行对齐 NestJS gen.service.ts 的 DB 部分；与 db.c 共用同一连接 + 锁（db_internal.h）
// gen 为平台级工具：无租户过滤、无 del_flag（硬删除）；用户输入一律 db_escape 转义防注入
#include "modules/tool/db_gen.h"
#include "common/db_internal.h"
#include "common/log.h"
#include "modules/tool/gen_util.h"
#include "common/env.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// 执行 SELECT（调用方持锁），失败打印返回 NULL
static MYSQL_RES *q(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_gen", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT（调用方持锁），失败返回 -1
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_gen", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
    return -1;
  }
  return (int)mysql_affected_rows(c);
}

// UTC now "YYYY-MM-DD HH:MM:SS"（进程恒 UTC）
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tmv);
}

// 安全 strncpy（保证终止符）
static void cpy(char *dst, const char *src, int size) {
  if (!src) { dst[0] = '\0'; return; }
  snprintf(dst, size, "%s", src);
}

// 数据库名（information_schema 查询用），单一入口 g_env
static const char *db_name(void) {
  return g_env.db_database;
}

// ========== 已导入生成表分页 ==========

char *db_gen_list_json(const char *table_name, const char *table_comment, int page_num, int page_size) {
  char where[1024];
  int woff = 0;
  db_lock();
  woff += snprintf(where + woff, sizeof(where) - woff, "1=1");
  if (table_name && table_name[0]) {
    char *esc = db_escape_dup(table_name);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND table_name LIKE '%%%s%%'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (table_comment && table_comment[0]) {
    char *esc = db_escape_dup(table_comment);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND table_comment LIKE '%%%s%%'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }

  long total = 0;
  char csql[1200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM gen_table WHERE %s", where);
  MYSQL_RES *cres = q(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[1400];
  snprintf(sql, sizeof(sql),
    "SELECT table_id, table_name, table_comment, class_name, tpl_category, package_name, "
    "module_name, business_name, function_name, function_author, gen_type, gen_path, "
    "parent_menu_id, create_time, update_time, remark "
    "FROM gen_table WHERE %s ORDER BY table_id DESC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "tableId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "tableName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "tableComment", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "className", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "tplCategory", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "packageName", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "moduleName", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "businessName", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "functionName", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "functionAuthor", row[9] ? row[9] : "");
      cJSON_AddStringToObject(o, "genType", row[10] ? row[10] : "");
      cJSON_AddStringToObject(o, "genPath", row[11] ? row[11] : "");
      if (row[12]) cJSON_AddNumberToObject(o, "parentMenuId", (double)atol(row[12]));
      else cJSON_AddNullToObject(o, "parentMenuId");
      cJSON_AddStringToObject(o, "createTime", row[13] ? row[13] : "");
      cJSON_AddStringToObject(o, "updateTime", row[14] ? row[14] : "");
      cJSON_AddStringToObject(o, "remark", row[15] ? row[15] : "");
      cJSON_AddItemToArray(rows, o);
    }
    mysql_free_result(res);
  }
  db_unlock();

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "rows", rows);
  cJSON_AddNumberToObject(data, "total", (double)total);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

// ========== 数据库待导入表分页（information_schema，手动分页）==========

char *db_gen_db_list_json(const char *table_name, const char *table_comment, int page_num, int page_size) {
  char where[1024];
  int woff = 0;
  db_lock();
  char dbesc[256]; db_escape(dbesc, db_name());
  woff += snprintf(where + woff, sizeof(where) - woff,
    "table_schema='%s' AND table_name NOT IN ('gen_table','gen_table_column') "
    "AND table_name NOT IN (SELECT table_name FROM gen_table)", dbesc);
  if (table_name && table_name[0]) {
    char *esc = db_escape_dup(table_name);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND table_name LIKE '%%%s%%'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (table_comment && table_comment[0]) {
    char *esc = db_escape_dup(table_comment);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND table_comment LIKE '%%%s%%'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }

  // 全量取出后手动分页（对齐 NestJS：先 query all 再 slice）
  char sql[1400];
  snprintf(sql, sizeof(sql),
    "SELECT table_name, table_comment, create_time FROM information_schema.tables "
    "WHERE %s ORDER BY create_time DESC", where);
  cJSON *all = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "tableName", row[0] ? row[0] : "");
      cJSON_AddStringToObject(o, "tableComment", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "createTime", row[2] ? row[2] : "");
      cJSON_AddItemToArray(all, o);
    }
    mysql_free_result(res);
  }
  db_unlock();

  int total = cJSON_GetArraySize(all);
  int skip = page_num > 0 ? (page_num - 1) * (page_size > 0 ? page_size : 10) : 0;
  int take = page_size > 0 ? page_size : 10;
  cJSON *rows = cJSON_CreateArray();
  for (int i = skip; i < skip + take && i < total; i++) {
    cJSON *item = cJSON_GetArrayItem(all, i);
    cJSON_AddItemToArray(rows, cJSON_Duplicate(item, 1));
  }
  cJSON_Delete(all);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "rows", rows);
  cJSON_AddNumberToObject(data, "total", (double)total);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

// ========== 装载 gen_table 行（内部，调用方持锁）==========

static void load_table_from_sql(const char *sql, gen_table_t *t) {
  memset(t, 0, sizeof(*t));
  t->parent_menu_id = -1;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      t->found = true;
      t->table_id = row[0] ? atol(row[0]) : 0;
      cpy(t->table_name, row[1], sizeof(t->table_name));
      cpy(t->table_comment, row[2], sizeof(t->table_comment));
      cpy(t->class_name, row[3], sizeof(t->class_name));
      cpy(t->tpl_category, row[4], sizeof(t->tpl_category));
      cpy(t->package_name, row[5], sizeof(t->package_name));
      cpy(t->module_name, row[6], sizeof(t->module_name));
      cpy(t->business_name, row[7], sizeof(t->business_name));
      cpy(t->function_name, row[8], sizeof(t->function_name));
      cpy(t->function_author, row[9], sizeof(t->function_author));
      cpy(t->gen_type, row[10], sizeof(t->gen_type));
      cpy(t->gen_path, row[11], sizeof(t->gen_path));
      t->parent_menu_id = row[12] ? atol(row[12]) : -1;
      cpy(t->tree_code, row[13], sizeof(t->tree_code));
      cpy(t->tree_parent_code, row[14], sizeof(t->tree_parent_code));
      cpy(t->tree_name, row[15], sizeof(t->tree_name));
      cpy(t->sub_table_name, row[16], sizeof(t->sub_table_name));
      cpy(t->sub_table_fk_name, row[17], sizeof(t->sub_table_fk_name));
    }
    mysql_free_result(res);
  }
}

static const char *TABLE_SELECT =
  "SELECT table_id, table_name, table_comment, class_name, tpl_category, package_name, "
  "module_name, business_name, function_name, function_author, gen_type, gen_path, "
  "parent_menu_id, tree_code, tree_parent_code, tree_name, sub_table_name, sub_table_fk_name "
  "FROM gen_table";

gen_table_t db_gen_find_table_by_id(long table_id) {
  gen_table_t t;
  char sql[1200];
  snprintf(sql, sizeof(sql), "%s WHERE table_id=%ld LIMIT 1", TABLE_SELECT, table_id);
  db_lock();
  load_table_from_sql(sql, &t);
  db_unlock();
  return t;
}

gen_table_t db_gen_find_table_by_name(const char *table_name) {
  gen_table_t t;
  char sql[1300];
  db_lock();
  char *esc = db_escape_dup(table_name ? table_name : "");
  if (!esc) {
    db_unlock();
    memset(&t, 0, sizeof(t));
    t.parent_menu_id = -1;
    return t;
  }
  snprintf(sql, sizeof(sql), "%s WHERE table_name='%s' LIMIT 1", TABLE_SELECT, esc);
  free(esc);
  load_table_from_sql(sql, &t);
  db_unlock();
  return t;
}

int db_gen_load_columns(long table_id, gen_column_t *out, int max) {
  char sql[800];
  snprintf(sql, sizeof(sql),
    "SELECT column_id, table_id, column_name, column_comment, column_type, java_type, java_field, "
    "is_pk, is_increment, is_required, is_insert, is_edit, is_list, is_query, query_type, html_type, "
    "dict_type, sort FROM gen_table_column WHERE table_id=%ld ORDER BY sort ASC", table_id);
  int n = 0;
  db_lock();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && n < max) {
      gen_column_t *c = &out[n++];
      memset(c, 0, sizeof(*c));
      c->column_id = row[0] ? atol(row[0]) : 0;
      c->table_id = row[1] ? atol(row[1]) : 0;
      cpy(c->column_name, row[2], sizeof(c->column_name));
      cpy(c->column_comment, row[3], sizeof(c->column_comment));
      cpy(c->column_type, row[4], sizeof(c->column_type));
      cpy(c->java_type, row[5], sizeof(c->java_type));
      cpy(c->java_field, row[6], sizeof(c->java_field));
      cpy(c->is_pk, row[7], sizeof(c->is_pk));
      cpy(c->is_increment, row[8], sizeof(c->is_increment));
      cpy(c->is_required, row[9], sizeof(c->is_required));
      cpy(c->is_insert, row[10], sizeof(c->is_insert));
      cpy(c->is_edit, row[11], sizeof(c->is_edit));
      cpy(c->is_list, row[12], sizeof(c->is_list));
      cpy(c->is_query, row[13], sizeof(c->is_query));
      cpy(c->query_type, row[14], sizeof(c->query_type));
      cpy(c->html_type, row[15], sizeof(c->html_type));
      cpy(c->dict_type, row[16], sizeof(c->dict_type));
      c->sort = row[17] ? atol(row[17]) : 0;
    }
    mysql_free_result(res);
  }
  db_unlock();
  return n;
}

// ========== DB 列结构（information_schema），内部用 ==========

typedef struct {
  char column_name[256];
  char column_comment[512];
  char column_type[128];
  char is_nullable[8];
  char column_key[16];
  char extra[64];
} db_col_t;

// 读取某表列（调用方持锁）。返回数量，写入 out（最多 max）
static int read_db_columns(const char *table_name, db_col_t *out, int max) {
  char dbesc[256], sql[1100];
  db_escape(dbesc, db_name());
  char *tesc = db_escape_dup(table_name ? table_name : "");
  if (!tesc) return 0;
  snprintf(sql, sizeof(sql),
    "SELECT column_name, column_comment, column_type, is_nullable, column_key, extra "
    "FROM information_schema.columns WHERE table_schema='%s' AND table_name='%s' ORDER BY ordinal_position",
    dbesc, tesc);
  free(tesc);
  int n = 0;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && n < max) {
      db_col_t *c = &out[n++];
      memset(c, 0, sizeof(*c));
      cpy(c->column_name, row[0], sizeof(c->column_name));
      cpy(c->column_comment, row[1], sizeof(c->column_comment));
      cpy(c->column_type, row[2], sizeof(c->column_type));
      cpy(c->is_nullable, row[3], sizeof(c->is_nullable));
      cpy(c->column_key, row[4], sizeof(c->column_key));
      cpy(c->extra, row[5], sizeof(c->extra));
    }
    mysql_free_result(res);
  }
  return n;
}

// DB 列 → gen_table_column INSERT（调用方持锁），对齐 buildColumn 默认勾选/推断
static void insert_column_row(long table_id, const db_col_t *col, int sort, const char *now) {
  const char *java_type = gen_mysql_to_java_type(col->column_type);
  int is_pk = strcmp(col->column_key, "PRI") == 0;
  bool is_base = gen_is_base_column(col->column_name);
  bool is_text = gen_is_text_type(col->column_type);
  const char *html_type = gen_infer_html_type(col->column_name, java_type, is_text);
  char java_field[256];
  gen_to_camel_case(col->column_name, java_field, sizeof(java_field));

  const char *s_pk = is_pk ? "1" : "0";
  const char *s_inc = strstr(col->extra, "auto_increment") ? "1" : "0";
  const char *s_req = (strcmp(col->is_nullable, "NO") == 0 && !is_pk && !is_base) ? "1" : "0";
  const char *s_ins = is_pk ? "0" : "1";
  const char *s_edit = (is_pk || is_base) ? "0" : "1";
  const char *s_list = is_base ? "0" : "1";

  char cn[512], cc[1024], ct[256], jf[512], ht[128];
  db_escape(cn, col->column_name);
  db_escape(cc, col->column_comment);
  db_escape(ct, col->column_type);
  db_escape(jf, java_field);
  db_escape(ht, html_type);

  char sql[3000];
  snprintf(sql, sizeof(sql),
    "INSERT INTO gen_table_column (table_id, column_name, column_comment, column_type, java_type, "
    "java_field, is_pk, is_increment, is_required, is_insert, is_edit, is_list, is_query, query_type, "
    "html_type, dict_type, sort, create_time, update_time) VALUES "
    "(%ld, '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '0', 'EQ', '%s', '', %d, '%s', '%s')",
    table_id, cn, cc, ct, java_type, jf, s_pk, s_inc, s_req, s_ins, s_edit, s_list, ht, sort, now, now);
  exec_sql(sql);
}

// ========== 导入表 ==========

db_result_t db_gen_import_tables(const char *const *table_names, int count) {
  db_result_t out = { 0 };
  char now[32];
  utc_now(now, sizeof(now));
  db_lock();
  for (int i = 0; i < count; i++) {
    const char *tn = table_names[i];
    if (!tn || !tn[0]) continue;
    char *tesc = db_escape_dup(tn);
    if (!tesc) continue;

    // 查重
    char esql[700];
    snprintf(esql, sizeof(esql), "SELECT 1 FROM gen_table WHERE table_name='%s' LIMIT 1", tesc);
    MYSQL_RES *eres = q(esql);
    int exists = 0;
    if (eres) { if (mysql_fetch_row(eres)) exists = 1; mysql_free_result(eres); }
    if (exists) { free(tesc); continue; }

    // 表注释
    char dbesc[256], msql[900];
    db_escape(dbesc, db_name());
    snprintf(msql, sizeof(msql),
      "SELECT table_comment FROM information_schema.tables WHERE table_schema='%s' AND table_name='%s'",
      dbesc, tesc);
    char table_comment[512] = "";
    MYSQL_RES *mres = q(msql);
    if (mres) {
      MYSQL_ROW r = mysql_fetch_row(mres);
      if (r && r[0]) cpy(table_comment, r[0], sizeof(table_comment));
      mysql_free_result(mres);
    }

    char stripped[256], business[256], class_name[256];
    gen_strip_table_prefix(tn, stripped, sizeof(stripped));
    gen_to_camel_case(stripped, business, sizeof(business));
    gen_to_pascal_case(stripped, class_name, sizeof(class_name));
    const char *function_name = table_comment[0] ? table_comment : business;

    char cc_esc[1024], biz_esc[512], cls_esc[512], fn_esc[1024];
    db_escape(cc_esc, table_comment);
    db_escape(biz_esc, business);
    db_escape(cls_esc, class_name);
    db_escape(fn_esc, function_name);

    char isql[2400];
    snprintf(isql, sizeof(isql),
      "INSERT INTO gen_table (table_name, table_comment, class_name, business_name, module_name, "
      "function_name, function_author, tpl_category, package_name, gen_type, gen_path, tree_code, "
      "tree_parent_code, tree_name, sub_table_name, sub_table_fk_name, create_time, update_time) VALUES "
      "('%s', '%s', '%s', '%s', 'system', '%s', '', 'crud', '', '0', '/', '', '', '', '', '', '%s', '%s')",
      tesc, cc_esc, cls_esc, biz_esc, fn_esc, now, now);
    free(tesc);
    if (exec_sql(isql) < 0) {
      snprintf(out.err, sizeof(out.err), "导入失败");
      db_unlock();
      return out;
    }
    long table_id = (long)mysql_insert_id(db_conn());

    db_col_t cols[512];
    int ncols = read_db_columns(tn, cols, 512);
    for (int j = 0; j < ncols; j++) insert_column_row(table_id, &cols[j], j + 1, now);
  }
  db_unlock();
  out.ok = true;
  return out;
}

// ========== 修改生成配置 ==========

// camelCase dto 键 → snake 列白名单（表行）
typedef struct { const char *field; const char *column; int is_num; } field_map_t;

static const field_map_t TABLE_MAP[] = {
  { "tableComment", "table_comment", 0 }, { "className", "class_name", 0 },
  { "functionName", "function_name", 0 }, { "functionAuthor", "function_author", 0 },
  { "remark", "remark", 0 }, { "genType", "gen_type", 0 }, { "genPath", "gen_path", 0 },
  { "moduleName", "module_name", 0 }, { "businessName", "business_name", 0 },
  { "packageName", "package_name", 0 }, { "parentMenuId", "parent_menu_id", 1 },
  { "tplCategory", "tpl_category", 0 }, { "treeCode", "tree_code", 0 },
  { "treeName", "tree_name", 0 }, { "treeParentCode", "tree_parent_code", 0 },
  { "subTableName", "sub_table_name", 0 }, { "subTableFkName", "sub_table_fk_name", 0 },
};

static const field_map_t COLUMN_MAP[] = {
  { "columnComment", "column_comment", 0 }, { "javaType", "java_type", 0 },
  { "javaField", "java_field", 0 }, { "isInsert", "is_insert", 0 }, { "isEdit", "is_edit", 0 },
  { "isList", "is_list", 0 }, { "isQuery", "is_query", 0 }, { "isRequired", "is_required", 0 },
  { "queryType", "query_type", 0 }, { "htmlType", "html_type", 0 },
  { "dictType", "dict_type", 0 }, { "sort", "sort", 1 },
};

// 从 cJSON 取字段值并拼成 "col='val'" 或 "col=num" 片段；缺省键返回 0（不写）
static int build_set_clause(cJSON *obj, const field_map_t *map, int map_count, char *buf, int size) {
  int off = 0;
  for (int i = 0; i < map_count; i++) {
    cJSON *it = cJSON_GetObjectItem(obj, map[i].field);
    if (!it) continue;  // 缺省键跳过（对齐 TypeORM 跳过 undefined）
    if (map[i].is_num) {
      long v = cJSON_IsNumber(it) ? (long)it->valuedouble
             : (cJSON_IsString(it) && it->valuestring[0]) ? atol(it->valuestring) : 0;
      off += snprintf(buf + off, size - off, ", %s=%ld", map[i].column, v);
    } else {
      const char *s = cJSON_IsString(it) ? it->valuestring : "";
      char *esc = db_escape_dup(s ? s : "");
      if (!esc) continue;  // OOM 跳过该字段
      off += snprintf(buf + off, size - off, ", %s='%s'", map[i].column, esc);
      free(esc);
    }
    if (off >= size - 1) break;
  }
  return off;
}

db_result_t db_gen_update(const char *body_json) {
  db_result_t out = { 0 };
  cJSON *body = body_json ? cJSON_Parse(body_json) : NULL;
  if (!body) { snprintf(out.err, sizeof(out.err), "参数校验失败"); return out; }

  cJSON *tid = cJSON_GetObjectItem(body, "tableId");
  long table_id = cJSON_IsNumber(tid) ? (long)tid->valuedouble
                : (cJSON_IsString(tid) && tid->valuestring[0]) ? atol(tid->valuestring) : 0;
  char now[32];
  utc_now(now, sizeof(now));

  db_lock();
  // 存在性校验
  char chk[256];
  snprintf(chk, sizeof(chk), "SELECT 1 FROM gen_table WHERE table_id=%ld LIMIT 1", table_id);
  MYSQL_RES *cres = q(chk);
  int exists = 0;
  if (cres) { if (mysql_fetch_row(cres)) exists = 1; mysql_free_result(cres); }
  if (!exists) {
    db_unlock();
    cJSON_Delete(body);
    snprintf(out.err, sizeof(out.err), "生成配置不存在");
    return out;
  }

  // 表行白名单 UPDATE（始终带 update_time）
  char setbuf[4096];
  build_set_clause(body, TABLE_MAP, sizeof(TABLE_MAP) / sizeof(TABLE_MAP[0]), setbuf, sizeof(setbuf));
  char tsql[4300];
  snprintf(tsql, sizeof(tsql), "UPDATE gen_table SET update_time='%s'%s WHERE table_id=%ld", now, setbuf, table_id);
  exec_sql(tsql);

  // 列逐条 UPDATE（仅 columnId>0）
  cJSON *columns = cJSON_GetObjectItem(body, "columns");
  if (cJSON_IsArray(columns)) {
    cJSON *col = NULL;
    cJSON_ArrayForEach(col, columns) {
      cJSON *cid = cJSON_GetObjectItem(col, "columnId");
      long column_id = cJSON_IsNumber(cid) ? (long)cid->valuedouble
                     : (cJSON_IsString(cid) && cid->valuestring[0]) ? atol(cid->valuestring) : 0;
      if (column_id <= 0) continue;
      char colset[4096];
      build_set_clause(col, COLUMN_MAP, sizeof(COLUMN_MAP) / sizeof(COLUMN_MAP[0]), colset, sizeof(colset));
      char csql[4300];
      snprintf(csql, sizeof(csql),
        "UPDATE gen_table_column SET update_time='%s'%s WHERE column_id=%ld", now, colset, column_id);
      exec_sql(csql);
    }
  }
  db_unlock();
  cJSON_Delete(body);
  out.ok = true;
  return out;
}

// ========== 删除 ==========

db_result_t db_gen_delete(const long *table_ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  int off = snprintf(in, sizeof(in), "(");
  for (int i = 0; i < count; i++) {
    int _n = snprintf(in + off, sizeof(in) - off, "%s%ld", i ? "," : "", table_ids[i]);
    if (_n > 0) { off += _n; if (off >= (int)sizeof(in)) { off = (int)sizeof(in) - 1; break; } }
  }
  snprintf(in + off, sizeof(in) - off, ")");

  char sql[4300];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM gen_table WHERE table_id IN %s", in);
  int a1 = exec_sql(sql);
  snprintf(sql, sizeof(sql), "DELETE FROM gen_table_column WHERE table_id IN %s", in);
  int a2 = exec_sql(sql);
  db_unlock();
  if (a1 < 0 || a2 < 0) {
    snprintf(out.err, sizeof(out.err), "删除失败");
    return out;
  }
  out.ok = true;
  return out;
}

// ========== 同步数据库 ==========

db_result_t db_gen_synch_db(const char *table_name) {
  db_result_t out = { 0 };
  char now[32];
  utc_now(now, sizeof(now));

  db_lock();
  char *esc = db_escape_dup(table_name ? table_name : "");
  if (!esc) {
    db_unlock();
    snprintf(out.err, sizeof(out.err), "同步失败");
    return out;
  }
  char tsql[700];
  snprintf(tsql, sizeof(tsql), "SELECT table_id FROM gen_table WHERE table_name='%s' LIMIT 1", esc);
  free(esc);
  long table_id = 0;
  int found = 0;
  MYSQL_RES *tres = q(tsql);
  if (tres) {
    MYSQL_ROW r = mysql_fetch_row(tres);
    if (r && r[0]) { table_id = atol(r[0]); found = 1; }
    mysql_free_result(tres);
  }
  if (!found) {
    db_unlock();
    snprintf(out.err, sizeof(out.err), "未导入该表");
    return out;
  }

  // DB 当前列
  db_col_t db_cols[512];
  int n_db = read_db_columns(table_name, db_cols, 512);

  // 已配置列名（取 column_name + count）
  char qsql[256];
  snprintf(qsql, sizeof(qsql), "SELECT column_name FROM gen_table_column WHERE table_id=%ld", table_id);
  char existing[512][256];
  int n_existing = 0;
  MYSQL_RES *eres = q(qsql);
  if (eres) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(eres)) != NULL && n_existing < 512) {
      cpy(existing[n_existing++], row[0] ? row[0] : "", 256);
    }
    mysql_free_result(eres);
  }

  // 新增：DB 有但配置无
  int add_idx = 0;
  for (int i = 0; i < n_db; i++) {
    int seen = 0;
    for (int j = 0; j < n_existing; j++) if (strcmp(db_cols[i].column_name, existing[j]) == 0) { seen = 1; break; }
    if (!seen) {
      insert_column_row(table_id, &db_cols[i], n_existing + add_idx + 1, now);
      add_idx++;
    }
  }

  // 删除：配置有但 DB 无
  for (int j = 0; j < n_existing; j++) {
    int in_db = 0;
    for (int i = 0; i < n_db; i++) if (strcmp(existing[j], db_cols[i].column_name) == 0) { in_db = 1; break; }
    if (!in_db) {
      char cesc[512], dsql[800];
      db_escape(cesc, existing[j]);
      snprintf(dsql, sizeof(dsql),
        "DELETE FROM gen_table_column WHERE table_id=%ld AND column_name='%s'", table_id, cesc);
      exec_sql(dsql);
    }
  }
  db_unlock();
  out.ok = true;
  return out;
}

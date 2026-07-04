// sys_menu CRUD 查询（db_rbac.h 菜单段实现）。与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）
// 逐字对齐 NestJS sys_menu.service.ts / 已 PASS 的 server_cpp MenuService.cc
// menu 表无 tenant_id / del_flag；mpath 物化路径维护；关联表 sys_role_menu delete+insert
// 用户输入一律 db_escape 转义；程序数据（id/order_num 等）直接拼；错误打全堆栈
#include "common/db_rbac.h"
#include "common/db_internal.h"
#include "common/log.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// ===== 本文件内部原语（调用方持锁 db_lock）=====

// 执行非查询 SQL，0 成功
static int menu_exec(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_menu", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
    return -1;
  }
  return 0;
}

// 执行查询返回结果集（调用方 mysql_free_result）。失败打印并返回 NULL
static MYSQL_RES *menu_query(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_menu", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// UTC now（DB 始终存 UTC，对齐通用规则）
static void menu_utc_now(char *out, int size) {
  time_t now = time(NULL);
  struct tm tm_utc;
  gmtime_r(&now, &tm_utc);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tm_utc);
}

// 取菜单 mpath（找到写 out 返回 1；未找到返回 0）。调用方持锁
static int menu_mpath_by_id(long menu_id, char *out, int out_size) {
  char sql[128];
  snprintf(sql, sizeof(sql), "SELECT mpath FROM sys_menu WHERE menu_id=%ld LIMIT 1", menu_id);
  MYSQL_RES *res = menu_query(sql);
  int found = 0;
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      snprintf(out, out_size, "%s", row[0] ? row[0] : "");
      found = 1;
    }
    mysql_free_result(res);
  }
  return found;
}

// 把已转义串包成 SQL 字面量 "'值'"（调用方 free）。OOM 返回 NULL
static char *menu_quote_dup(const char *escaped) {
  size_t n = strlen(escaped) + 3;
  char *out = malloc(n);
  if (out) snprintf(out, n, "'%s'", escaped);
  return out;
}

// ===== 列表/详情 JSON =====

// 把一行菜单按 list/outList 字段集组装成对象（扁平，含 parentId）
static cJSON *menu_row_brief(MYSQL_ROW row) {
  cJSON *m = cJSON_CreateObject();
  cJSON_AddNumberToObject(m, "menuId", row[0] ? (double)atol(row[0]) : 0);
  cJSON_AddStringToObject(m, "createTime", row[1] ? row[1] : "");
  cJSON_AddStringToObject(m, "menuName", row[2] ? row[2] : "");
  cJSON_AddNumberToObject(m, "orderNum", row[3] ? (double)atol(row[3]) : 0);
  cJSON_AddStringToObject(m, "status", row[4] ? row[4] : "");
  cJSON_AddStringToObject(m, "perms", row[5] ? row[5] : "");
  cJSON_AddStringToObject(m, "icon", row[6] ? row[6] : "");
  cJSON_AddStringToObject(m, "component", row[7] ? row[7] : "");
  cJSON_AddStringToObject(m, "menuType", row[8] ? row[8] : "");
  cJSON_AddNumberToObject(m, "parentId", row[9] ? (double)atol(row[9]) : 0);
  return m;
}

char *db_menu_list_json(const char *menu_name, const char *status) {
  cJSON *arr = cJSON_CreateArray();
  char sql[1024];
  db_lock();
  int off = snprintf(sql, sizeof(sql),
    "SELECT menu_id, create_time, menu_name, order_num, status, perms, icon, component, menu_type, "
    "IFNULL(parent_menu_id,0) AS parent_id FROM sys_menu WHERE 1=1");
  if (menu_name && menu_name[0]) {
    char *esc = db_escape_dup(menu_name);
    if (esc) {
      int _n = snprintf(sql + off, sizeof(sql) - off, " AND menu_name LIKE '%%%s%%'", esc);
      if (_n > 0) { off += _n; if (off >= (int)sizeof(sql)) off = (int)sizeof(sql) - 1; }
      free(esc);
    }
  }
  if (status && status[0]) {
    char *esc = db_escape_dup(status);
    if (esc) {
      int _n = snprintf(sql + off, sizeof(sql) - off, " AND status='%s'", esc);
      if (_n > 0) { off += _n; if (off >= (int)sizeof(sql)) off = (int)sizeof(sql) - 1; }
      free(esc);
    }
  }
  snprintf(sql + off, sizeof(sql) - off, " ORDER BY order_num ASC, create_time ASC");
  MYSQL_RES *res = menu_query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) cJSON_AddItemToArray(arr, menu_row_brief(row));
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

char *db_menu_one_json(long menu_id) {
  char sql[512];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT menu_id, create_time, menu_name, order_num, status, perms, icon, component, menu_type, "
    "is_frame, is_cache, visible, path, query, IFNULL(parent_menu_id,0) AS parent_id "
    "FROM sys_menu WHERE menu_id=%ld LIMIT 1", menu_id);
  MYSQL_RES *res = menu_query(sql);
  cJSON *m = NULL;
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      m = cJSON_CreateObject();
      cJSON_AddNumberToObject(m, "menuId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(m, "createTime", row[1] ? row[1] : "");
      cJSON_AddStringToObject(m, "menuName", row[2] ? row[2] : "");
      cJSON_AddNumberToObject(m, "orderNum", row[3] ? (double)atol(row[3]) : 0);
      cJSON_AddStringToObject(m, "status", row[4] ? row[4] : "");
      cJSON_AddStringToObject(m, "perms", row[5] ? row[5] : "");
      cJSON_AddStringToObject(m, "icon", row[6] ? row[6] : "");
      cJSON_AddStringToObject(m, "component", row[7] ? row[7] : "");
      cJSON_AddStringToObject(m, "menuType", row[8] ? row[8] : "");
      cJSON_AddNumberToObject(m, "isFrame", row[9] ? (double)atol(row[9]) : 0);
      cJSON_AddStringToObject(m, "isCache", row[10] ? row[10] : "");
      cJSON_AddStringToObject(m, "visible", row[11] ? row[11] : "");
      cJSON_AddStringToObject(m, "path", row[12] ? row[12] : "");
      cJSON_AddStringToObject(m, "query", row[13] ? row[13] : "");
      cJSON_AddNumberToObject(m, "parentId", row[14] ? (double)atol(row[14]) : 0);
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!m) return strdup("null");
  char *out = cJSON_PrintUnformatted(m);
  cJSON_Delete(m);
  return out;
}

char *db_menu_out_list_json(long menu_id) {
  cJSON *arr = cJSON_CreateArray();
  char sql[640];
  db_lock();
  // 排除自身及子树：concat('.',mpath) NOT LIKE '%.menuId.%'（menuId 程序数据，安全）
  snprintf(sql, sizeof(sql),
    "SELECT menu_id, create_time, menu_name, order_num, status, perms, icon, component, menu_type, "
    "IFNULL(parent_menu_id,0) AS parent_id FROM sys_menu "
    "WHERE concat('.', mpath) NOT LIKE '%%.%ld.%%' ORDER BY order_num ASC, create_time ASC", menu_id);
  MYSQL_RES *res = menu_query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) cJSON_AddItemToArray(arr, menu_row_brief(row));
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

// ===== 菜单树 treeselect（{id,label,parentId} 程序建树）=====

typedef struct {
  long id;
  long parent_id;
  char label[64];
} tnode_t;

static cJSON *menu_build_tree(tnode_t *rows, int count, long parent_id) {
  cJSON *children = cJSON_CreateArray();
  for (int i = 0; i < count; i++) {
    if (rows[i].parent_id != parent_id) continue;
    cJSON *node = cJSON_CreateObject();
    cJSON_AddNumberToObject(node, "id", (double)rows[i].id);
    cJSON_AddStringToObject(node, "label", rows[i].label);
    cJSON *kids = menu_build_tree(rows, count, rows[i].id);
    if (cJSON_GetArraySize(kids) > 0) cJSON_AddItemToObject(node, "children", kids);
    else cJSON_Delete(kids);
    cJSON_AddItemToArray(children, node);
  }
  return children;
}

char *db_menu_treeselect_json(void) {
  tnode_t rows[1024];
  int count = 0;
  db_lock();
  MYSQL_RES *res = menu_query(
    "SELECT menu_id, menu_name, IFNULL(parent_menu_id,0) AS parent_id FROM sys_menu ORDER BY order_num ASC");
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && count < 1024) {
      rows[count].id = row[0] ? atol(row[0]) : 0;
      snprintf(rows[count].label, sizeof(rows[count].label), "%s", row[1] ? row[1] : "");
      rows[count].parent_id = row[2] ? atol(row[2]) : 0;
      count++;
    }
    mysql_free_result(res);
  }
  db_unlock();
  cJSON *tree = menu_build_tree(rows, count, 0);
  char *out = cJSON_PrintUnformatted(tree);
  cJSON_Delete(tree);
  return out;
}

// ===== 角色的菜单 checkedKeys（menu_check_strictly 父子联动）=====

char *db_menu_checked_keys_json(long role_id) {
  struct { long menu_id; char mpath[256]; } rows[1024];
  int count = 0;
  int strictly = 0;
  char sql[512];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT m.menu_id, m.mpath, r.menu_check_strictly FROM sys_menu m "
    "INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id "
    "INNER JOIN sys_role r ON r.role_id = rm.role_id "
    "WHERE rm.role_id=%ld AND r.del_flag='0'", role_id);
  MYSQL_RES *res = menu_query(sql);
  if (res) {
    MYSQL_ROW row;
    int first = 1;
    while ((row = mysql_fetch_row(res)) != NULL && count < 1024) {
      rows[count].menu_id = row[0] ? atol(row[0]) : 0;
      snprintf(rows[count].mpath, sizeof(rows[count].mpath), "%s", row[1] ? row[1] : "");
      if (first) { strictly = row[2] ? (atoi(row[2]) != 0) : 0; first = 0; }
      count++;
    }
    mysql_free_result(res);
  }
  db_unlock();

  cJSON *arr = cJSON_CreateArray();
  for (int i = 0; i < count; i++) {
    if (strictly) {
      // 父子联动：排除「是其它选中项祖先」的节点（只留叶子）
      int is_ancestor = 0;
      char needle[32];
      snprintf(needle, sizeof(needle), ".%ld.", rows[i].menu_id);
      for (int j = 0; j < count; j++) {
        if (j == i) continue;
        char dotted[260];
        snprintf(dotted, sizeof(dotted), ".%s", rows[j].mpath);
        if (strstr(dotted, needle)) { is_ancestor = 1; break; }
      }
      if (is_ancestor) continue;
    }
    cJSON_AddItemToArray(arr, cJSON_CreateNumber((double)rows[i].menu_id));
  }
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

// ===== 受影响用户（含子树）：菜单 perms/状态/删除变更后失效登录态 =====

// 共用查询：持有该菜单(含子树)的用户 id。调用方持锁
static int menu_affected_locked(long menu_id, long *out, int max) {
  char sql[512];
  // 含子树：菜单本身 OR 其后代（concat('.',mpath) LIKE '%.menuId.%'），menu_id 程序数据安全
  snprintf(sql, sizeof(sql),
    "SELECT DISTINCT ur.user_id FROM sys_menu m "
    "JOIN sys_role_menu rm ON rm.menu_id = m.menu_id "
    "JOIN sys_user_role ur ON ur.role_id = rm.role_id "
    "WHERE m.menu_id=%ld OR concat('.', m.mpath) LIKE '%%.%ld.%%'", menu_id, menu_id);
  int n = 0;
  MYSQL_RES *res = menu_query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && n < max) {
      if (row[0]) out[n++] = atol(row[0]);
    }
    mysql_free_result(res);
  }
  return n;
}

int db_menu_affected_user_ids(long menu_id, long *out, int max) {
  db_lock();
  int n = menu_affected_locked(menu_id, out, max);
  db_unlock();
  return n;
}

// ===== 新增/编辑菜单（mpath 维护 + 防挂到自身子树）=====

db_result_t db_menu_add_or_update(long menu_id, long parent_id, const char *menu_name, long order_num,
                                  const char *path, const char *component, const char *query_str,
                                  int is_frame, const char *menu_type, const char *visible,
                                  const char *status, const char *perms, const char *icon,
                                  const char *is_cache, const char *remark, const char *cu_by) {
  db_result_t r = { 0 };
  char parent_mpath[256] = "";
  char old_mpath[256] = "";
  int is_update = menu_id != 0;

  // 预转义所有用户输入字符串（持锁内转义；db_escape 需 g_conn，调用方持锁）
  db_lock();

  // 父菜单 mpath
  if (parent_id) {
    if (!menu_mpath_by_id(parent_id, parent_mpath, sizeof(parent_mpath))) {
      db_unlock();
      snprintf(r.err, sizeof(r.err), "父菜单不存在");
      return r;
    }
  }

  // 编辑：取旧 mpath + 防挂到自身或其子孙下
  if (is_update) {
    menu_mpath_by_id(menu_id, old_mpath, sizeof(old_mpath));
    if (parent_id) {
      char dotted[260], needle[32];
      snprintf(dotted, sizeof(dotted), ".%s", parent_mpath);
      snprintf(needle, sizeof(needle), ".%ld.", menu_id);
      if (strstr(dotted, needle)) {
        db_unlock();
        snprintf(r.err, sizeof(r.err), "不能将菜单挂载到自身或其子菜单下");
        return r;
      }
    }
  }

  // 转义各字段（堆缓冲，杜绝定长栈溢出；任一 OOM 全部释放后返回错误）
  char *e_name = db_escape_dup(menu_name ? menu_name : "");
  char *e_path = db_escape_dup(path ? path : "");
  char *e_comp = db_escape_dup(component ? component : "");
  char *e_query = db_escape_dup(query_str ? query_str : "");
  char *e_type = db_escape_dup(menu_type ? menu_type : "");
  char *e_visible = db_escape_dup(visible && visible[0] ? visible : "0");
  char *e_status = db_escape_dup(status && status[0] ? status : "0");
  char *e_perms = db_escape_dup(perms ? perms : "");
  char *e_icon = db_escape_dup(icon && icon[0] ? icon : "#");
  char *e_cache = db_escape_dup(is_cache && is_cache[0] ? is_cache : "0");
  char *e_remark = db_escape_dup(remark ? remark : "");
  char *e_by = db_escape_dup(cu_by ? cu_by : "");
  if (!e_name || !e_path || !e_comp || !e_query || !e_type || !e_visible ||
      !e_status || !e_perms || !e_icon || !e_cache || !e_remark || !e_by) {
    free(e_name); free(e_path); free(e_comp); free(e_query); free(e_type); free(e_visible);
    free(e_status); free(e_perms); free(e_icon); free(e_cache); free(e_remark); free(e_by);
    db_unlock();
    snprintf(r.err, sizeof(r.err), "oom");
    return r;
  }

  // 可空列：值空 → NULL，否则 '值'（转义后长度不定，用堆缓冲）
  char *comp_v, *query_v, *perms_v;
  char parent_v[24];
  comp_v = (component && component[0]) ? menu_quote_dup(e_comp) : strdup("NULL");
  query_v = (query_str && query_str[0]) ? menu_quote_dup(e_query) : strdup("NULL");
  perms_v = (perms && perms[0]) ? menu_quote_dup(e_perms) : strdup("NULL");
  if (parent_id) snprintf(parent_v, sizeof(parent_v), "%ld", parent_id);
  else snprintf(parent_v, sizeof(parent_v), "NULL");
  if (!comp_v || !query_v || !perms_v) {
    free(e_name); free(e_path); free(e_comp); free(e_query); free(e_type); free(e_visible);
    free(e_status); free(e_perms); free(e_icon); free(e_cache); free(e_remark); free(e_by);
    free(comp_v); free(query_v); free(perms_v);
    db_unlock();
    snprintf(r.err, sizeof(r.err), "oom");
    return r;
  }

  char now[32];
  menu_utc_now(now, sizeof(now));
  // SQL 长度不再受定长栈缓冲约束（component/query/perms/remark 等可较长），动态分配
  size_t sql_cap = 1024 + strlen(e_name) + strlen(e_path) + strlen(comp_v) + strlen(query_v) +
                   strlen(e_type) + strlen(e_visible) + strlen(e_status) + strlen(perms_v) +
                   strlen(e_icon) + strlen(e_cache) + strlen(e_remark) + strlen(e_by) * 2;
  char *sql = malloc(sql_cap);
  if (!sql) {
    free(e_name); free(e_path); free(e_comp); free(e_query); free(e_type); free(e_visible);
    free(e_status); free(e_perms); free(e_icon); free(e_cache); free(e_remark); free(e_by);
    free(comp_v); free(query_v); free(perms_v);
    db_unlock();
    snprintf(r.err, sizeof(r.err), "oom");
    return r;
  }

  if (is_update) {
    snprintf(sql, sql_cap,
      "UPDATE sys_menu SET menu_name='%s', order_num=%ld, path='%s', component=%s, query=%s, "
      "is_frame=%d, is_cache='%s', menu_type='%s', visible='%s', status='%s', perms=%s, icon='%s', "
      "remark='%s', parent_menu_id=%s, update_by='%s', update_time='%s' WHERE menu_id=%ld",
      e_name, order_num, e_path, comp_v, query_v, is_frame, e_cache, e_type, e_visible, e_status,
      perms_v, e_icon, e_remark, parent_v, e_by, now, menu_id);
    if (menu_exec(sql) != 0) {
      free(sql);
      free(e_name); free(e_path); free(e_comp); free(e_query); free(e_type); free(e_visible);
      free(e_status); free(e_perms); free(e_icon); free(e_cache); free(e_remark); free(e_by);
      free(comp_v); free(query_v); free(perms_v);
      db_unlock(); snprintf(r.err, sizeof(r.err), "update failed"); return r;
    }
  } else {
    snprintf(sql, sql_cap,
      "INSERT INTO sys_menu (menu_name, order_num, path, component, query, is_frame, is_cache, "
      "menu_type, visible, status, perms, icon, parent_menu_id, mpath, remark, "
      "create_by, update_by, create_time, update_time) VALUES "
      "('%s', %ld, '%s', %s, %s, %d, '%s', '%s', '%s', '%s', %s, '%s', %s, '', '%s', '%s', '%s', '%s', '%s')",
      e_name, order_num, e_path, comp_v, query_v, is_frame, e_cache, e_type, e_visible, e_status,
      perms_v, e_icon, parent_v, e_remark, e_by, e_by, now, now);
    if (menu_exec(sql) != 0) {
      free(sql);
      free(e_name); free(e_path); free(e_comp); free(e_query); free(e_type); free(e_visible);
      free(e_status); free(e_perms); free(e_icon); free(e_cache); free(e_remark); free(e_by);
      free(comp_v); free(query_v); free(perms_v);
      db_unlock(); snprintf(r.err, sizeof(r.err), "insert failed"); return r;
    }
    menu_id = (long)mysql_insert_id(db_conn());
  }
  free(sql);
  free(e_name); free(e_path); free(e_comp); free(e_query); free(e_type); free(e_visible);
  free(e_status); free(e_perms); free(e_icon); free(e_cache); free(e_remark); free(e_by);
  free(comp_v); free(query_v); free(perms_v);

  // mpath = 父 mpath + 自身 id + '.'
  char new_mpath[300];
  snprintf(new_mpath, sizeof(new_mpath), "%s%ld.", parent_mpath, menu_id);
  if (strcmp(old_mpath, new_mpath) != 0) {
    char esc[600], usql[800];
    db_escape(esc, new_mpath);
    snprintf(usql, sizeof(usql), "UPDATE sys_menu SET mpath='%s' WHERE menu_id=%ld", esc, menu_id);
    menu_exec(usql);
  }
  // 改父级时刷新所有子孙 mpath 前缀
  if (is_update && old_mpath[0] && strcmp(old_mpath, new_mpath) != 0) {
    char old_esc[600], new_esc[600], like_esc[600], old_like[300], rsql[2400];
    db_escape(old_esc, old_mpath);
    db_escape(new_esc, new_mpath);
    snprintf(old_like, sizeof(old_like), "%s%%", old_mpath);
    db_escape(like_esc, old_like);
    snprintf(rsql, sizeof(rsql),
      "UPDATE sys_menu SET mpath=REPLACE(mpath, '%s', '%s') WHERE mpath LIKE '%s' AND menu_id != %ld",
      old_esc, new_esc, like_esc, menu_id);
    menu_exec(rsql);
  }

  r.ok = true;
  r.affected = menu_id;
  db_unlock();
  return r;
}

bool db_menu_has_children(long menu_id) {
  char sql[128];
  db_lock();
  snprintf(sql, sizeof(sql), "SELECT 1 FROM sys_menu WHERE parent_menu_id=%ld LIMIT 1", menu_id);
  MYSQL_RES *res = menu_query(sql);
  bool has = false;
  if (res) { has = mysql_fetch_row(res) != NULL; mysql_free_result(res); }
  db_unlock();
  return has;
}

db_result_t db_menu_delete(long menu_id, long *out, int max, int *out_count) {
  db_result_t r = { 0 };
  *out_count = 0;
  char sql[128];
  db_lock();
  snprintf(sql, sizeof(sql), "SELECT 1 FROM sys_menu WHERE menu_id=%ld LIMIT 1", menu_id);
  MYSQL_RES *res = menu_query(sql);
  int exists = res && mysql_fetch_row(res) != NULL;
  if (res) mysql_free_result(res);
  if (!exists) { db_unlock(); r.ok = true; return r; } // 不存在视作成功（幂等）

  // 删除前取受影响用户，删除后失效其登录态（由 handler 清缓存）
  *out_count = menu_affected_locked(menu_id, out, max);

  char dsql[128];
  snprintf(dsql, sizeof(dsql), "DELETE FROM sys_role_menu WHERE menu_id=%ld", menu_id);
  menu_exec(dsql);
  snprintf(dsql, sizeof(dsql), "DELETE FROM sys_menu WHERE menu_id=%ld", menu_id);
  if (menu_exec(dsql) != 0) { db_unlock(); snprintf(r.err, sizeof(r.err), "delete failed"); return r; }
  r.ok = true;
  db_unlock();
  return r;
}

// MySQL 封装实现（libmysqlclient）。单连接 + 互斥锁串行化（骨架阶段）
#include "common/db.h"
#include "common/db_internal.h"
#include "common/env.h"
#include "common/log.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static MYSQL *g_conn = NULL;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

// ===== 暴露给 db_rbac.c 的内部原语（同一连接 + 同一把锁串行化）=====
void db_lock(void) { pthread_mutex_lock(&g_lock); }
void db_unlock(void) { pthread_mutex_unlock(&g_lock); }
MYSQL *db_conn(void) { return g_conn; }

// 转义用户输入到 out（out 至少 2*len+1）。调用方持锁（暴露给 db_rbac.c）
void db_escape(char *out, const char *in) {
  mysql_real_escape_string(g_conn, out, in, (unsigned long)strlen(in));
}

// 堆缓冲转义：返回 malloc 的转义结果（调用方 free），杜绝定长栈缓冲溢出。
// in 为 NULL 时按空串处理。调用方持锁
char *db_escape_dup(const char *in) {
  if (in == NULL) in = "";
  size_t len = strlen(in);
  char *out = malloc(len * 2 + 1);
  if (out == NULL) return NULL;
  mysql_real_escape_string(g_conn, out, in, (unsigned long)len);
  return out;
}

void db_init(void) {
  g_conn = mysql_init(NULL);
  if (g_conn == NULL) {
    log_error("db", "mysql_init 失败");
    exit(1);
  }
  // 连接字符集 utf8mb4，自动重连
  mysql_options(g_conn, MYSQL_SET_CHARSET_NAME, "utf8mb4");
  my_bool reconnect = 1;
  mysql_options(g_conn, MYSQL_OPT_RECONNECT, &reconnect);
  if (mysql_real_connect(g_conn, g_env.db_host, g_env.db_user, g_env.db_password,
                         g_env.db_database, g_env.db_port, NULL, 0) == NULL) {
    log_error("db", "连接失败: %s", mysql_error(g_conn));
    exit(1);
  }
}

// 转义用户输入到 out（out 至少 2*len+1）。调用方持锁
static void escape(char *out, const char *in) {
  mysql_real_escape_string(g_conn, out, in, (unsigned long)strlen(in));
}

// 执行查询并返回结果集（调用方 mysql_free_result）。失败打印并返回 NULL。调用方持锁
static MYSQL_RES *query(const char *sql) {
  if (mysql_query(g_conn, sql) != 0) {
    log_error("db", "查询失败: %s\nSQL: %s", mysql_error(g_conn), sql);
    return NULL;
  }
  return mysql_store_result(g_conn);
}

db_login_user_t db_find_login_user(const char *username, long tenant_id) {
  db_login_user_t out = { 0 };
  char esc[128];
  char sql[512];
  pthread_mutex_lock(&g_lock);
  escape(esc, username);
  if (tenant_id >= 0) {
    snprintf(sql, sizeof(sql),
      "SELECT user_id, password, tenant_id FROM sys_user "
      "WHERE user_name='%s' AND del_flag='0' AND status='0' AND tenant_id=%ld LIMIT 1",
      esc, tenant_id);
  } else {
    snprintf(sql, sizeof(sql),
      "SELECT user_id, password, tenant_id FROM sys_user "
      "WHERE user_name='%s' AND del_flag='0' AND status='0' LIMIT 1", esc);
  }
  MYSQL_RES *res = query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      out.user_id = atol(row[0]);
      if (row[1]) { strncpy(out.password, row[1], sizeof(out.password) - 1); }
      out.tenant_id = row[2] ? atol(row[2]) : 0;
      out.found = true;
    }
    mysql_free_result(res);
  }
  pthread_mutex_unlock(&g_lock);
  return out;
}

db_auth_row_t db_find_auth_row(long user_id) {
  db_auth_row_t out = { 0 };
  char sql[256];
  pthread_mutex_lock(&g_lock);
  snprintf(sql, sizeof(sql),
    "SELECT tenant_id, status, del_flag FROM sys_user WHERE user_id=%ld LIMIT 1", user_id);
  MYSQL_RES *res = query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      out.tenant_id = row[0] ? atol(row[0]) : 0;
      strncpy(out.status, row[1] ? row[1] : "1", sizeof(out.status) - 1);
      strncpy(out.del_flag, row[2] ? row[2] : "2", sizeof(out.del_flag) - 1);
      out.found = true;
    }
    mysql_free_result(res);
  }
  pthread_mutex_unlock(&g_lock);
  return out;
}

db_user_info_t db_find_user_info(long user_id) {
  db_user_info_t out = { 0 };
  char sql[512];
  pthread_mutex_lock(&g_lock);
  // 程序关联部门（LEFT JOIN sys_dept，无外键），过滤停用/删除
  snprintf(sql, sizeof(sql),
    "SELECT u.user_id, u.user_name, u.nick_name, d.dept_id, d.dept_name, "
    "IFNULL(u.avatar,''), IFNULL(u.email,''), IFNULL(u.phonenumber,''), IFNULL(u.sex,'0') "
    "FROM sys_user u "
    "LEFT JOIN sys_dept d ON d.dept_id = u.dept_dept_id AND d.del_flag='0' AND d.status='0' "
    "WHERE u.user_id=%ld AND u.del_flag='0' AND u.status='0' LIMIT 1", user_id);
  MYSQL_RES *res = query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      out.user_id = atol(row[0]);
      strncpy(out.user_name, row[1] ? row[1] : "", sizeof(out.user_name) - 1);
      strncpy(out.nick_name, row[2] ? row[2] : "", sizeof(out.nick_name) - 1);
      out.dept_id = row[3] ? atol(row[3]) : 0;
      strncpy(out.dept_name, row[4] ? row[4] : "", sizeof(out.dept_name) - 1);
      strncpy(out.avatar, row[5] ? row[5] : "", sizeof(out.avatar) - 1);
      strncpy(out.email, row[6] ? row[6] : "", sizeof(out.email) - 1);
      strncpy(out.phonenumber, row[7] ? row[7] : "", sizeof(out.phonenumber) - 1);
      strncpy(out.sex, row[8] ? row[8] : "0", sizeof(out.sex) - 1);
      out.found = true;
    }
    mysql_free_result(res);
  }
  pthread_mutex_unlock(&g_lock);
  return out;
}

bool db_user_allow_multi_session(long user_id) {
  char sql[160];
  bool allow = false;
  pthread_mutex_lock(&g_lock);
  snprintf(sql, sizeof(sql),
    "SELECT allow_multi_session FROM sys_user WHERE user_id=%ld LIMIT 1", user_id);
  MYSQL_RES *res = query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) allow = atoi(row[0]) != 0;
    mysql_free_result(res);
  }
  pthread_mutex_unlock(&g_lock);
  return allow;
}

int db_find_role_keys(long user_id, char out_keys[][64], int max) {
  char sql[384];
  int n = 0;
  pthread_mutex_lock(&g_lock);
  snprintf(sql, sizeof(sql),
    "SELECT r.role_key FROM sys_user_role ur "
    "JOIN sys_role r ON r.role_id = ur.role_id AND r.del_flag='0' AND r.status='0' "
    "WHERE ur.user_id=%ld", user_id);
  MYSQL_RES *res = query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && n < max) {
      if (row[0]) { strncpy(out_keys[n], row[0], 63); out_keys[n][63] = '\0'; n++; }
    }
    mysql_free_result(res);
  }
  pthread_mutex_unlock(&g_lock);
  return n;
}

int db_find_role_ids(long user_id, long *out_ids, int max) {
  char sql[384];
  int n = 0;
  pthread_mutex_lock(&g_lock);
  snprintf(sql, sizeof(sql),
    "SELECT r.role_id FROM sys_user_role ur "
    "JOIN sys_role r ON r.role_id = ur.role_id AND r.del_flag='0' AND r.status='0' "
    "WHERE ur.user_id=%ld", user_id);
  MYSQL_RES *res = query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && n < max) {
      if (row[0]) out_ids[n++] = atol(row[0]);
    }
    mysql_free_result(res);
  }
  pthread_mutex_unlock(&g_lock);
  return n;
}

char *db_find_role_objs_json(long user_id) {
  cJSON *arr = cJSON_CreateArray();
  char sql[384];
  pthread_mutex_lock(&g_lock);
  snprintf(sql, sizeof(sql),
    "SELECT r.role_id, r.role_key, r.data_scope FROM sys_user_role ur "
    "JOIN sys_role r ON r.role_id = ur.role_id AND r.del_flag='0' AND r.status='0' "
    "WHERE ur.user_id=%ld", user_id);
  MYSQL_RES *res = query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *obj = cJSON_CreateObject();
      cJSON_AddNumberToObject(obj, "roleId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(obj, "roleKey", row[1] ? row[1] : "");
      cJSON_AddStringToObject(obj, "dataScope", row[2] ? row[2] : "");
      cJSON_AddItemToArray(arr, obj);
    }
    mysql_free_result(res);
  }
  pthread_mutex_unlock(&g_lock);
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

bool db_user_is_admin(long user_id) {
  char keys[16][64];
  int n = db_find_role_keys(user_id, keys, 16);
  for (int i = 0; i < n; i++) {
    if (strcmp(keys[i], "admin") == 0) return true;
  }
  return false;
}

// 拼接 IN (...) 子句到 buf；role_ids 为程序数据，安全
static void build_in_clause(char *buf, int size, const long *role_ids, int count) {
  int off = 0;
  off += snprintf(buf + off, size - off, "(");
  for (int i = 0; i < count; i++) {
    off += snprintf(buf + off, size - off, "%s%ld", i ? "," : "", role_ids[i]);
  }
  snprintf(buf + off, size - off, ")");
}

char *db_perms_by_roles_json(const long *role_ids, int role_count) {
  cJSON *arr = cJSON_CreateArray();
  if (role_count > 0) {
    char in_clause[1024];
    build_in_clause(in_clause, sizeof(in_clause), role_ids, role_count);
    char sql[2048];
    pthread_mutex_lock(&g_lock);
    // 去重权限标识（对齐 getAllPermissionsByRoles），perms 非空
    snprintf(sql, sizeof(sql),
      "SELECT DISTINCT m.perms FROM sys_menu m "
      "JOIN sys_role_menu rm ON rm.menu_id = m.menu_id "
      "JOIN sys_role r ON r.role_id = rm.role_id AND r.del_flag='0' AND r.status='0' "
      "WHERE m.perms IS NOT NULL AND m.perms != '' AND r.role_id IN %s", in_clause);
    MYSQL_RES *res = query(sql);
    if (res) {
      MYSQL_ROW row;
      while ((row = mysql_fetch_row(res)) != NULL) {
        if (row[0] && row[0][0]) cJSON_AddItemToArray(arr, cJSON_CreateString(row[0]));
      }
      mysql_free_result(res);
    }
    pthread_mutex_unlock(&g_lock);
  }
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

// 骨架版菜单树：取 M/C 菜单（admin 取全部，否则按角色），程序按 parent_menu_id 建树
// 输出字段够前端渲染（name/path/component/meta/children/hidden）；完整 Layout/ParentView 包装见 knownGaps
typedef struct {
  long menu_id;
  long parent_id;
  char menu_name[64];
  char path[200];
  char component[256];
  char menu_type[2];
  char visible[2];
  char icon[100];
} menu_row_t;

static cJSON *build_menu_node(menu_row_t *rows, int count, long parent_id) {
  cJSON *children = cJSON_CreateArray();
  for (int i = 0; i < count; i++) {
    if (rows[i].parent_id != parent_id) continue;
    cJSON *node = cJSON_CreateObject();
    cJSON_AddStringToObject(node, "path", rows[i].path);
    cJSON_AddStringToObject(node, "component", rows[i].component[0] ? rows[i].component : "Layout");
    cJSON_AddBoolToObject(node, "hidden", strcmp(rows[i].visible, "0") != 0);
    cJSON *meta = cJSON_CreateObject();
    cJSON_AddStringToObject(meta, "title", rows[i].menu_name);
    cJSON_AddStringToObject(meta, "icon", rows[i].icon);
    cJSON_AddItemToObject(node, "meta", meta);
    cJSON *kids = build_menu_node(rows, count, rows[i].menu_id);
    if (cJSON_GetArraySize(kids) > 0) cJSON_AddItemToObject(node, "children", kids);
    else cJSON_Delete(kids);
    cJSON_AddItemToArray(children, node);
  }
  return children;
}

char *db_router_tree_json(bool is_admin, const long *role_ids, int role_count) {
  menu_row_t rows[512];
  int count = 0;
  char sql[2048];
  pthread_mutex_lock(&g_lock);
  if (is_admin) {
    snprintf(sql, sizeof(sql),
      "SELECT menu_id, IFNULL(parent_menu_id,0), menu_name, path, IFNULL(component,''), "
      "menu_type, visible, icon FROM sys_menu "
      "WHERE menu_type IN ('M','C') AND status='0' ORDER BY order_num ASC");
  } else if (role_count > 0) {
    char in_clause[1024];
    build_in_clause(in_clause, sizeof(in_clause), role_ids, role_count);
    snprintf(sql, sizeof(sql),
      "SELECT DISTINCT m.menu_id, IFNULL(m.parent_menu_id,0), m.menu_name, m.path, IFNULL(m.component,''), "
      "m.menu_type, m.visible, m.icon FROM sys_menu m "
      "JOIN sys_role_menu rm ON rm.menu_id = m.menu_id "
      "JOIN sys_role r ON r.role_id = rm.role_id AND r.del_flag='0' AND r.status='0' "
      "WHERE m.menu_type IN ('M','C') AND m.status='0' AND r.role_id IN %s ORDER BY m.order_num ASC",
      in_clause);
  } else {
    pthread_mutex_unlock(&g_lock);
    return strdup("[]");
  }
  MYSQL_RES *res = query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && count < 512) {
      menu_row_t *m = &rows[count++];
      m->menu_id = atol(row[0]);
      m->parent_id = atol(row[1]);
      strncpy(m->menu_name, row[2] ? row[2] : "", sizeof(m->menu_name) - 1);
      strncpy(m->path, row[3] ? row[3] : "", sizeof(m->path) - 1);
      strncpy(m->component, row[4] ? row[4] : "", sizeof(m->component) - 1);
      strncpy(m->menu_type, row[5] ? row[5] : "C", sizeof(m->menu_type) - 1);
      strncpy(m->visible, row[6] ? row[6] : "0", sizeof(m->visible) - 1);
      strncpy(m->icon, row[7] ? row[7] : "#", sizeof(m->icon) - 1);
    }
    mysql_free_result(res);
  }
  pthread_mutex_unlock(&g_lock);

  cJSON *tree = build_menu_node(rows, count, 0); // 顶层 parent_id=0
  char *out = cJSON_PrintUnformatted(tree);
  cJSON_Delete(tree);
  return out;
}

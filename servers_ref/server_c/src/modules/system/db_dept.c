// sys_dept CRUD 查询实现（db_rbac.h 中部门段声明的落地）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 列名/逻辑逐字对齐 NestJS sys_dept.service.ts；树由程序按 parent_dept_id 建；软删 del_flag '2'
// 多租户：tenant_id<0 不过滤；>=0 按该租户过滤/落号
#include "common/db_rbac.h"
#include "common/db_internal.h"
#include "common/log.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// 执行 SELECT，返回结果集（调用方 mysql_free_result）。失败打印并返回 NULL。调用方持锁
static MYSQL_RES *q(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_dept", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_dept", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
    return -1;
  }
  return (int)mysql_affected_rows(c);
}

// 拼租户过滤片段（tenant_id<0 不过滤）。alias 为表名或别名（程序常量，安全）
static int tenant_and(char *buf, int size, int off, const char *alias, long tenant_id) {
  if (tenant_id < 0) return off;
  int n = snprintf(buf + off, size - off, " AND %s.tenant_id=%ld", alias, tenant_id);
  if (n > 0) { off += n; if (off >= size) off = size - 1; }
  return off;
}

// 可空字符串列：空串→NULL，否则 'escaped'。out 需足够大。失败(OOM)写 NULL。调用方须持锁
static void sql_str_or_null(char *out, int size, const char *v) {
  if (!v || !v[0]) {
    snprintf(out, size, "NULL");
    return;
  }
  char *esc = db_escape_dup(v);
  if (!esc) {
    snprintf(out, size, "NULL");
    return;
  }
  snprintf(out, size, "'%s'", esc);
  free(esc);
}

// UTC now 字符串 "YYYY-MM-DD HH:MM:SS"（进程 TZ=UTC，见 env_load）
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tmv);
}

// ===== 内部：取部门核心（mpath + tenant_id），按租户过滤。found 写回 =====
typedef struct {
  char mpath[256];
  long tenant_id;
  bool found;
} dept_core_t;

static dept_core_t find_core(long dept_id, long tenant_id) {
  dept_core_t out = { 0 };
  char sql[256];
  int off = snprintf(sql, sizeof(sql),
    "SELECT mpath, tenant_id FROM sys_dept WHERE dept_id=%ld", dept_id);
  tenant_and(sql, sizeof(sql), off, "sys_dept", tenant_id);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      strncpy(out.mpath, row[0] ? row[0] : "", sizeof(out.mpath) - 1);
      out.tenant_id = row[1] ? atol(row[1]) : 0;
      out.found = true;
    }
    mysql_free_result(res);
  }
  return out;
}

// ========== 列表 ==========

char *db_dept_list_json(const char *dept_name, const char *status, long tenant_id) {
  cJSON *arr = cJSON_CreateArray();
  char sql[1024];
  db_lock();
  int off = snprintf(sql, sizeof(sql),
    "SELECT dept_id, create_time, dept_name, order_num, status, IFNULL(parent_dept_id,0) "
    "FROM sys_dept WHERE del_flag='0'");
  if (dept_name && dept_name[0]) {
    char *esc = db_escape_dup(dept_name);
    if (esc) {
      int _n = snprintf(sql + off, sizeof(sql) - off, " AND dept_name LIKE '%%%s%%'", esc);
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
  off = tenant_and(sql, sizeof(sql), off, "sys_dept", tenant_id);
  snprintf(sql + off, sizeof(sql) - off, " ORDER BY order_num ASC, create_time ASC");
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *d = cJSON_CreateObject();
      cJSON_AddNumberToObject(d, "deptId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(d, "createTime", row[1] ? row[1] : "");
      cJSON_AddStringToObject(d, "deptName", row[2] ? row[2] : "");
      cJSON_AddNumberToObject(d, "orderNum", row[3] ? (double)atol(row[3]) : 0);
      cJSON_AddStringToObject(d, "status", row[4] ? row[4] : "");
      cJSON_AddNumberToObject(d, "parentId", row[5] ? (double)atol(row[5]) : 0);
      cJSON_AddItemToArray(arr, d);
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

// ========== 单部门原始（findRawById） ==========

char *db_dept_one_json(long dept_id, long tenant_id) {
  char sql[512];
  int off = snprintf(sql, sizeof(sql),
    "SELECT dept_id, create_time, dept_name, order_num, status, leader, phone, email, "
    "IFNULL(parent_dept_id,0) FROM sys_dept WHERE del_flag='0' AND dept_id=%ld", dept_id);
  db_lock();
  tenant_and(sql, sizeof(sql), off, "sys_dept", tenant_id);
  MYSQL_RES *res = q(sql);
  cJSON *d = NULL;
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      d = cJSON_CreateObject();
      cJSON_AddNumberToObject(d, "deptId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(d, "createTime", row[1] ? row[1] : "");
      cJSON_AddStringToObject(d, "deptName", row[2] ? row[2] : "");
      cJSON_AddNumberToObject(d, "orderNum", row[3] ? (double)atol(row[3]) : 0);
      cJSON_AddStringToObject(d, "status", row[4] ? row[4] : "");
      cJSON_AddStringToObject(d, "leader", row[5] ? row[5] : "");
      cJSON_AddStringToObject(d, "phone", row[6] ? row[6] : "");
      cJSON_AddStringToObject(d, "email", row[7] ? row[7] : "");
      cJSON_AddNumberToObject(d, "parentId", row[8] ? (double)atol(row[8]) : 0);
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!d) return strdup("null");
  char *out = cJSON_PrintUnformatted(d);
  cJSON_Delete(d);
  return out;
}

// ========== 排除自身及子树（outList） ==========

char *db_dept_out_list_json(long dept_id, long tenant_id) {
  cJSON *arr = cJSON_CreateArray();
  char sql[512];
  int off = snprintf(sql, sizeof(sql),
    "SELECT dept_id, create_time, dept_name, order_num, status, IFNULL(parent_dept_id,0) "
    "FROM sys_dept WHERE del_flag='0' AND concat('.',mpath) NOT LIKE '%%.%ld.%%'", dept_id);
  db_lock();
  tenant_and(sql, sizeof(sql), off, "sys_dept", tenant_id);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *d = cJSON_CreateObject();
      cJSON_AddNumberToObject(d, "deptId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(d, "createTime", row[1] ? row[1] : "");
      cJSON_AddStringToObject(d, "deptName", row[2] ? row[2] : "");
      cJSON_AddNumberToObject(d, "orderNum", row[3] ? (double)atol(row[3]) : 0);
      cJSON_AddStringToObject(d, "status", row[4] ? row[4] : "");
      cJSON_AddNumberToObject(d, "parentId", row[5] ? (double)atol(row[5]) : 0);
      cJSON_AddItemToArray(arr, d);
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

// ===== 树构建（对齐 SharedService.handleTree：parentId 不在集合内者为根）=====
typedef struct {
  long id;
  long parent_id;
  char label[128];
} dept_tree_row_t;

static int id_in_set(const dept_tree_row_t *rows, int count, long id) {
  for (int i = 0; i < count; i++) if (rows[i].id == id) return 1;
  return 0;
}

static cJSON *build_children(const dept_tree_row_t *rows, int count, long parent_id) {
  cJSON *children = cJSON_CreateArray();
  for (int i = 0; i < count; i++) {
    if (rows[i].parent_id != parent_id) continue;
    cJSON *node = cJSON_CreateObject();
    cJSON_AddNumberToObject(node, "id", (double)rows[i].id);
    cJSON_AddStringToObject(node, "label", rows[i].label);
    cJSON_AddNumberToObject(node, "parentId", (double)rows[i].parent_id);
    cJSON *kids = build_children(rows, count, rows[i].id);
    if (cJSON_GetArraySize(kids) > 0) cJSON_AddItemToObject(node, "children", kids);
    else cJSON_Delete(kids);
    cJSON_AddItemToArray(children, node);
  }
  return children;
}

char *db_dept_treeselect_json(const char *data_scope_sql, long tenant_id, bool by_org) {
  dept_tree_row_t rows[1024];
  int count = 0;
  char sql[3072];
  int off;
  db_lock();
  if (by_org) {
    // treeselectByOrg：INNER JOIN sys_user 关联 createBy=user.userName + 可选 dataScope（别名 dept/user）
    off = snprintf(sql, sizeof(sql),
      "SELECT dept.dept_id, dept.dept_name, IFNULL(dept.parent_dept_id,0) "
      "FROM sys_dept dept INNER JOIN sys_user user ON dept.create_by = user.user_name "
      "WHERE dept.del_flag='0'");
    off = tenant_and(sql, sizeof(sql), off, "dept", tenant_id);
    if (data_scope_sql && data_scope_sql[0]) {
      int _n = snprintf(sql + off, sizeof(sql) - off, " AND %s", data_scope_sql);
      if (_n > 0) { off += _n; if (off >= (int)sizeof(sql)) off = (int)sizeof(sql) - 1; }
    }
  } else {
    off = snprintf(sql, sizeof(sql),
      "SELECT dept_id, dept_name, IFNULL(parent_dept_id,0) FROM sys_dept WHERE del_flag='0'");
    tenant_and(sql, sizeof(sql), off, "sys_dept", tenant_id);
  }
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && count < 1024) {
      dept_tree_row_t *r = &rows[count++];
      r->id = row[0] ? atol(row[0]) : 0;
      strncpy(r->label, row[1] ? row[1] : "", sizeof(r->label) - 1);
      r->label[sizeof(r->label) - 1] = '\0';
      r->parent_id = row[2] ? atol(row[2]) : 0;
    }
    mysql_free_result(res);
  }
  db_unlock();

  // 根 = parentId 不在结果集 id 中（对齐 handleTree）
  cJSON *tree = cJSON_CreateArray();
  for (int i = 0; i < count; i++) {
    if (id_in_set(rows, count, rows[i].parent_id)) continue;
    cJSON *node = cJSON_CreateObject();
    cJSON_AddNumberToObject(node, "id", (double)rows[i].id);
    cJSON_AddStringToObject(node, "label", rows[i].label);
    cJSON_AddNumberToObject(node, "parentId", (double)rows[i].parent_id);
    cJSON *kids = build_children(rows, count, rows[i].id);
    if (cJSON_GetArraySize(kids) > 0) cJSON_AddItemToObject(node, "children", kids);
    else cJSON_Delete(kids);
    cJSON_AddItemToArray(tree, node);
  }
  char *out = cJSON_PrintUnformatted(tree);
  cJSON_Delete(tree);
  return out;
}

// ========== 角色的部门 checkedKeys ==========

char *db_dept_checked_keys_json(long role_id, long tenant_id) {
  cJSON *arr = cJSON_CreateArray();
  char sql[640];
  int off = snprintf(sql, sizeof(sql),
    "SELECT dept.dept_id FROM sys_dept dept "
    "INNER JOIN sys_role_dept rd ON rd.dept_id = dept.dept_id "
    "INNER JOIN sys_role role ON role.role_id = rd.role_id AND role.del_flag='0' "
    "WHERE rd.role_id=%ld AND dept.del_flag='0'", role_id);
  db_lock();
  tenant_and(sql, sizeof(sql), off, "dept", tenant_id);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      if (row[0]) cJSON_AddItemToArray(arr, cJSON_CreateNumber((double)atol(row[0])));
    }
    mysql_free_result(res);
  }
  db_unlock();
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

// ========== 新增/编辑（mpath 维护 + 防挂自身子树） ==========

db_result_t db_dept_add_or_update(long dept_id, long parent_id, const char *dept_name, long order_num,
                                  const char *leader, const char *phone, const char *email,
                                  const char *status, const char *remark, const char *cu_by, long tenant_id) {
  db_result_t out = { 0 };
  db_lock();

  // 父部门 mpath（parent_id>0 时校验存在 + 取 mpath）
  char parent_mpath[256] = "";
  if (parent_id > 0) {
    dept_core_t parent = find_core(parent_id, tenant_id);
    if (!parent.found) {
      snprintf(out.err, sizeof(out.err), "父部门不存在");
      db_unlock();
      return out;
    }
    strncpy(parent_mpath, parent.mpath, sizeof(parent_mpath) - 1);
  }

  bool is_update = dept_id > 0;
  char old_mpath[256] = "";
  long eff_tenant = tenant_id; // 编辑时沿用既有租户号
  if (is_update) {
    dept_core_t exist = find_core(dept_id, tenant_id);
    if (!exist.found) {
      snprintf(out.err, sizeof(out.err), "部门不存在或不属于当前租户");
      db_unlock();
      return out;
    }
    eff_tenant = exist.tenant_id;
    strncpy(old_mpath, exist.mpath, sizeof(old_mpath) - 1);
    // 禁止挂到自身或子孙下：('.'+parentMpath) 含 '.'+deptId+'.'
    if (parent_id > 0) {
      char hay[260], needle[32];
      snprintf(hay, sizeof(hay), ".%s", parent_mpath);
      snprintf(needle, sizeof(needle), ".%ld.", dept_id);
      if (strstr(hay, needle)) {
        snprintf(out.err, sizeof(out.err), "不能将部门挂载到自身或其子部门下");
        db_unlock();
        return out;
      }
    }
  }

  char now[32];
  utc_now(now, sizeof(now));
  char *name_esc = db_escape_dup(dept_name ? dept_name : "");
  char *by_esc = db_escape_dup(cu_by ? cu_by : "");
  char leader_v[64], phone_v[40], email_v[128];
  sql_str_or_null(leader_v, sizeof(leader_v), leader);
  sql_str_or_null(phone_v, sizeof(phone_v), phone);
  sql_str_or_null(email_v, sizeof(email_v), email);
  // status 为单字符枚举('0'正常/'1'停用)：归一化到安全值，杜绝超长输入打爆定长缓冲（无需转义，值已受控）
  const char *status_esc = (status && (strcmp(status, "1") == 0)) ? "1" : "0";
  // remark/name/by 可较长，用 db_escape_dup 避免定长栈缓冲（持锁内调用，对齐 db_escape 要求）
  char *remark_esc = db_escape_dup(remark ? remark : "");
  if (!name_esc || !by_esc || !remark_esc) {
    snprintf(out.err, sizeof(out.err), "内存不足");
    free(name_esc);
    free(by_esc);
    free(remark_esc);
    db_unlock();
    return out;
  }

  char parent_col[32];
  if (parent_id > 0) snprintf(parent_col, sizeof(parent_col), "%ld", parent_id);
  else snprintf(parent_col, sizeof(parent_col), "NULL");

  long eff_id = dept_id;
  char sql[1792];
  if (exec_sql("START TRANSACTION") < 0) {
    snprintf(out.err, sizeof(out.err), "%s", is_update ? "更新失败" : "新增失败");
    free(name_esc);
    free(by_esc);
    free(remark_esc);
    db_unlock();
    return out;
  }
  if (is_update) {
    snprintf(sql, sizeof(sql),
      "UPDATE sys_dept SET dept_name='%s', order_num=%ld, leader=%s, phone=%s, email=%s, "
      "status='%s', parent_dept_id=%s, remark='%s', update_by='%s', update_time='%s' WHERE dept_id=%ld",
      name_esc, order_num, leader_v, phone_v, email_v, status_esc, parent_col, remark_esc, by_esc, now, dept_id);
    if (exec_sql(sql) < 0) {
      snprintf(out.err, sizeof(out.err), "更新失败");
      exec_sql("ROLLBACK");
      free(name_esc);
      free(by_esc);
      free(remark_esc);
      db_unlock();
      return out;
    }
  } else {
    snprintf(sql, sizeof(sql),
      "INSERT INTO sys_dept (dept_name, order_num, leader, phone, email, status, del_flag, "
      "parent_dept_id, mpath, tenant_id, create_by, update_by, create_time, update_time, remark) "
      "VALUES ('%s', %ld, %s, %s, %s, '%s', '0', %s, '', %ld, '%s', '%s', '%s', '%s', '%s')",
      name_esc, order_num, leader_v, phone_v, email_v, status_esc, parent_col,
      eff_tenant < 0 ? 0 : eff_tenant, by_esc, by_esc, now, now, remark_esc);
    if (exec_sql(sql) < 0) {
      snprintf(out.err, sizeof(out.err), "新增失败");
      exec_sql("ROLLBACK");
      free(name_esc);
      free(by_esc);
      free(remark_esc);
      db_unlock();
      return out;
    }
    eff_id = (long)mysql_insert_id(db_conn());
  }
  free(name_esc);
  free(by_esc);
  free(remark_esc);

  // mpath = parentMpath + deptId + '.'
  char new_mpath[280];
  snprintf(new_mpath, sizeof(new_mpath), "%s%ld.", parent_mpath, eff_id);
  if (!is_update || strcmp(old_mpath, new_mpath) != 0) {
    char ms[384];
    snprintf(ms, sizeof(ms), "UPDATE sys_dept SET mpath='%s' WHERE dept_id=%ld", new_mpath, eff_id);
    if (exec_sql(ms) < 0) {
      snprintf(out.err, sizeof(out.err), "%s", is_update ? "更新失败" : "新增失败");
      exec_sql("ROLLBACK");
      db_unlock();
      return out;
    }
  }
  // 改父级：同步刷新所有子孙 mpath 前缀
  if (is_update && old_mpath[0] && strcmp(old_mpath, new_mpath) != 0) {
    char rs[768];
    snprintf(rs, sizeof(rs),
      "UPDATE sys_dept SET mpath=REPLACE(mpath, '%s', '%s') WHERE mpath LIKE '%s%%' AND dept_id != %ld",
      old_mpath, new_mpath, old_mpath, eff_id);
    if (exec_sql(rs) < 0) {
      snprintf(out.err, sizeof(out.err), "更新失败");
      exec_sql("ROLLBACK");
      db_unlock();
      return out;
    }
  }
  if (exec_sql("COMMIT") < 0) {
    snprintf(out.err, sizeof(out.err), "%s", is_update ? "更新失败" : "新增失败");
    exec_sql("ROLLBACK");
    db_unlock();
    return out;
  }

  db_unlock();
  out.ok = true;
  out.affected = eff_id;
  return out;
}

// ========== 是否有子部门 ==========

bool db_dept_has_children(long dept_id, long tenant_id) {
  char sql[256];
  int off = snprintf(sql, sizeof(sql),
    "SELECT 1 FROM sys_dept WHERE del_flag='0' AND parent_dept_id=%ld", dept_id);
  bool has = false;
  db_lock();
  off = tenant_and(sql, sizeof(sql), off, "sys_dept", tenant_id);
  snprintf(sql + off, sizeof(sql) - off, " LIMIT 1");
  MYSQL_RES *res = q(sql);
  if (res) {
    if (mysql_fetch_row(res)) has = true;
    mysql_free_result(res);
  }
  db_unlock();
  return has;
}

// ========== 软删 ==========

db_result_t db_dept_delete(long dept_id, const char *update_by, long tenant_id) {
  db_result_t out = { 0 };
  char now[32];
  db_lock();
  char *by_esc = db_escape_dup(update_by ? update_by : "");
  if (!by_esc) {
    snprintf(out.err, sizeof(out.err), "删除失败");
    db_unlock();
    return out;
  }
  utc_now(now, sizeof(now));
  char sql[384];
  int off = snprintf(sql, sizeof(sql),
    "UPDATE sys_dept SET del_flag='2', update_by='%s', update_time='%s' WHERE dept_id=%ld",
    by_esc, now, dept_id);
  free(by_esc);
  tenant_and(sql, sizeof(sql), off, "sys_dept", tenant_id);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) {
    snprintf(out.err, sizeof(out.err), "删除失败");
    return out;
  }
  out.ok = true;
  out.affected = aff;
  return out;
}

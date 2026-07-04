// sys_role RBAC CRUD 查询（与 db.c 共用同一 MySQL 连接 + 锁，见 db_internal.h）
// 列名/逻辑逐字对齐 NestJS sys_role.service.ts + 参考 server_cpp RoleService.cc
// 软删 del_flag '0'存在/'2'删除；关联表 sys_role_menu/sys_role_dept/sys_user_role 用 delete+insert
// 用户输入一律 db_escape 转义；程序数据(id 数组)直接拼；tenant_id<0 表示不过滤
#include "common/db_rbac.h"
#include "common/db_internal.h"
#include "common/log.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// 执行查询返回结果集（调用方 mysql_free_result）。失败打印并返回 NULL。调用方持锁
static MYSQL_RES *rl_query(const char *sql) {
  MYSQL *conn = db_conn();
  if (mysql_query(conn, sql) != 0) {
    log_error("db_role", "查询失败: %s\nSQL: %s", mysql_error(conn), sql);
    return NULL;
  }
  return mysql_store_result(conn);
}

// 执行无结果集的写 SQL，成功返回 true（affected 写入受影响行数 / 新增主键）。调用方持锁
static bool rl_exec(const char *sql, long *out_affected, bool want_insert_id) {
  MYSQL *conn = db_conn();
  if (mysql_query(conn, sql) != 0) {
    log_error("db_role", "写入失败: %s\nSQL: %s", mysql_error(conn), sql);
    return false;
  }
  if (out_affected) *out_affected = want_insert_id ? (long)mysql_insert_id(conn) : (long)mysql_affected_rows(conn);
  return true;
}

// UTC now "YYYY-MM-DD HH:MM:SS"（进程恒 UTC，对齐时间显式写入约定）
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tm_utc;
  gmtime_r(&t, &tm_utc);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tm_utc);
}

// 拼 IN (id,id,...)（程序数据，安全）。out 至少够放
static void build_in_clause(char *buf, int size, const long *ids, int count) {
  int off = 0;
  off += snprintf(buf + off, size - off, "(");
  for (int i = 0; i < count; i++) off += snprintf(buf + off, size - off, "%s%ld", i ? "," : "", ids[i]);
  snprintf(buf + off, size - off, ")");
}

// 租户过滤片段：tenant_id>=0 → " AND <alias>.tenant_id=N"，否则空串
static void tenant_and(char *buf, int size, const char *alias, long tenant_id) {
  if (tenant_id >= 0) snprintf(buf, size, " AND %s.tenant_id=%ld", alias, tenant_id);
  else buf[0] = '\0';
}

// 取租户套餐允许的菜单 id 到 out（最多 max），返回数量；调用方须持锁。
// 对齐 NestJS getTenantAllowedMenuIds：tenant_id<=0(系统租户/未启用)→不受限，*unrestricted=true 返回 0；
// 租户不存在 / 套餐不存在 → 空集（返回 0，任何 menuId 都越界）
static int role_allowed_menus_locked(long tenant_id, long *out, int max, bool *unrestricted) {
  *unrestricted = false;
  if (tenant_id <= 0) { *unrestricted = true; return 0; }
  char sql[256];
  snprintf(sql, sizeof(sql),
    "SELECT package_id FROM sys_tenant WHERE tenant_id=%ld AND del_flag='0' LIMIT 1", tenant_id);
  long package_id = -1;
  MYSQL_RES *res = rl_query(sql);
  if (res) {
    MYSQL_ROW r = mysql_fetch_row(res);
    if (r && r[0]) package_id = atol(r[0]);
    mysql_free_result(res);
  }
  if (package_id < 0) return 0;  // 租户不存在 → 空集
  snprintf(sql, sizeof(sql),
    "SELECT menu_ids FROM sys_tenant_package WHERE package_id=%ld AND del_flag='0' LIMIT 1", package_id);
  int n = 0;
  res = rl_query(sql);
  if (res) {
    MYSQL_ROW r = mysql_fetch_row(res);
    if (r && r[0] && r[0][0]) {
      cJSON *arr = cJSON_Parse(r[0]);
      if (cJSON_IsArray(arr)) {
        cJSON *item = NULL;
        cJSON_ArrayForEach(item, arr) {
          if (n >= max) break;
          if (cJSON_IsNumber(item)) out[n++] = (long)item->valuedouble;
        }
      }
      cJSON_Delete(arr);
    }
    mysql_free_result(res);
  }
  return n;
}

// ========== 角色列表分页 ==========

char *db_role_list_json(const char *role_name, const char *role_key, const char *status,
                        const char *begin_utc, const char *end_utc, long tenant_id,
                        int page_num, int page_size) {
  char where[2048];
  int woff = 0;
  char ten[64];

  db_lock();
  tenant_and(ten, sizeof(ten), "sys_role", tenant_id);
  { int _n = snprintf(where + woff, sizeof(where) - woff, "del_flag='0'%s", ten); if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; } }

  // 用户输入转义后 Like / =（堆转义防溢出，用完即 free）
  if (role_name && role_name[0]) {
    char *esc = db_escape_dup(role_name);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND role_name LIKE '%%%s%%'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (role_key && role_key[0]) {
    char *esc = db_escape_dup(role_key);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND role_key LIKE '%%%s%%'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (status && status[0]) {
    char *esc = db_escape_dup(status);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND status='%s'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (begin_utc && begin_utc[0]) {
    char *esc = db_escape_dup(begin_utc);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND create_time>='%s'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (end_utc && end_utc[0]) {
    char *esc = db_escape_dup(end_utc);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND create_time<='%s'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }

  // total
  long total = 0;
  char csql[2200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM sys_role WHERE %s", where);
  MYSQL_RES *cres = rl_query(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  // rows（select 字段对齐 NestJS list select）
  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[2400];
  snprintf(sql, sizeof(sql),
    "SELECT role_id, role_name, role_key, role_sort, status, create_time, create_by, remark "
    "FROM sys_role WHERE %s ORDER BY role_sort ASC, create_time ASC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = rl_query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "roleId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "roleName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "roleKey", row[2] ? row[2] : "");
      cJSON_AddNumberToObject(o, "roleSort", row[3] ? (double)atol(row[3]) : 0);
      cJSON_AddStringToObject(o, "status", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "createTime", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "createBy", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "remark", row[7] ? row[7] : "");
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

// ========== 单角色 findById ==========

char *db_role_one_json(long role_id, long tenant_id) {
  char ten[64];
  char sql[512];
  db_lock();
  tenant_and(ten, sizeof(ten), "sys_role", tenant_id);
  snprintf(sql, sizeof(sql),
    "SELECT role_id, role_name, role_key, role_sort, data_scope, menu_check_strictly, dept_check_strictly, "
    "status, create_time, create_by, remark FROM sys_role WHERE role_id=%ld%s LIMIT 1", role_id, ten);
  cJSON *o = NULL;
  MYSQL_RES *res = rl_query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "roleId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "roleName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "roleKey", row[2] ? row[2] : "");
      cJSON_AddNumberToObject(o, "roleSort", row[3] ? (double)atol(row[3]) : 0);
      cJSON_AddStringToObject(o, "dataScope", row[4] ? row[4] : "1");
      cJSON_AddBoolToObject(o, "menuCheckStrictly", row[5] ? atoi(row[5]) != 0 : true);
      cJSON_AddBoolToObject(o, "deptCheckStrictly", row[6] ? atoi(row[6]) != 0 : true);
      cJSON_AddStringToObject(o, "status", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "createTime", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "createBy", row[9] ? row[9] : "");
      cJSON_AddStringToObject(o, "remark", row[10] ? row[10] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

// ========== 新增/编辑角色（重建 sys_role_menu）==========

db_result_t db_role_add_or_update(long role_id, const char *role_name, const char *role_key,
                                  long role_sort, const char *status, const char *remark,
                                  int menu_check_strictly, const char *create_or_update_by,
                                  long tenant_id, const long *menu_ids, int menu_count) {
  db_result_t res = { 0 };
  char now[32];
  utc_now(now, sizeof(now));
  // 转义所有用户输入（堆转义防溢出，统一在 fail/success 分支 free）
  char *e_name = NULL, *e_key = NULL, *e_status = NULL, *e_remark = NULL, *e_by = NULL;
  db_lock();
  e_name = db_escape_dup(role_name ? role_name : "");
  e_key = db_escape_dup(role_key ? role_key : "");
  e_status = db_escape_dup(status && status[0] ? status : "0");
  e_remark = db_escape_dup(remark ? remark : "");
  e_by = db_escape_dup(create_or_update_by ? create_or_update_by : "");
  if (!e_name || !e_key || !e_status || !e_remark || !e_by) {
    db_unlock();
    free(e_name); free(e_key); free(e_status); free(e_remark); free(e_by);
    snprintf(res.err, sizeof(res.err), "内存不足");
    return res;
  }
  int strict = menu_check_strictly ? 1 : 0;

  // 套餐越界校验（对齐 NestJS assertMenusInTenantPackage）：非系统租户时 menuIds 须为租户套餐子集
  if (menu_count > 0) {
    long allowed[2048];
    bool unrestricted = false;
    int allowed_count = role_allowed_menus_locked(tenant_id, allowed, 2048, &unrestricted);
    if (!unrestricted) {
      for (int i = 0; i < menu_count; i++) {
        bool ok = false;
        for (int j = 0; j < allowed_count; j++) if (allowed[j] == menu_ids[i]) { ok = true; break; }
        if (!ok) {
          db_unlock();
          free(e_name); free(e_key); free(e_status); free(e_remark); free(e_by);
          snprintf(res.err, sizeof(res.err), "所选菜单超出当前租户套餐范围");
          return res;
        }
      }
    }
  }

  long affected = 0;
  long new_role_id = role_id;
  if (role_id > 0) {
    char sql[2048];
    snprintf(sql, sizeof(sql),
      "UPDATE sys_role SET role_name='%s', role_key='%s', role_sort=%ld, status='%s', "
      "menu_check_strictly=%d, remark='%s', update_by='%s', update_time='%s' WHERE role_id=%ld",
      e_name, e_key, role_sort, e_status, strict, e_remark, e_by, now, role_id);
    if (!rl_exec(sql, &affected, false)) {
      db_unlock();
      free(e_name); free(e_key); free(e_status); free(e_remark); free(e_by);
      snprintf(res.err, sizeof(res.err), "更新角色失败");
      return res;
    }
  } else {
    long ten = tenant_id >= 0 ? tenant_id : 0;
    char sql[2048];
    snprintf(sql, sizeof(sql),
      "INSERT INTO sys_role (role_name, role_key, role_sort, data_scope, menu_check_strictly, "
      "dept_check_strictly, status, del_flag, tenant_id, create_by, update_by, create_time, update_time, remark) "
      "VALUES ('%s','%s',%ld,'1',%d,1,'%s','0',%ld,'%s','%s','%s','%s','%s')",
      e_name, e_key, role_sort, strict, e_status, ten, e_by, e_by, now, now, e_remark);
    if (!rl_exec(sql, &new_role_id, true)) {
      db_unlock();
      free(e_name); free(e_key); free(e_status); free(e_remark); free(e_by);
      snprintf(res.err, sizeof(res.err), "新增角色失败");
      return res;
    }
  }
  free(e_name); free(e_key); free(e_status); free(e_remark); free(e_by);

  // 重建 sys_role_menu：delete + 批量 insert
  char dsql[128];
  snprintf(dsql, sizeof(dsql), "DELETE FROM sys_role_menu WHERE role_id=%ld", new_role_id);
  rl_exec(dsql, NULL, false);
  if (menu_count > 0) {
    // 批量一条 INSERT（程序数据）
    int cap = 64 + menu_count * 24;
    char *isql = malloc(cap);
    int off = snprintf(isql, cap, "INSERT INTO sys_role_menu (role_id, menu_id) VALUES ");
    for (int i = 0; i < menu_count; i++)
      off += snprintf(isql + off, cap - off, "%s(%ld,%ld)", i ? "," : "", new_role_id, menu_ids[i]);
    rl_exec(isql, NULL, false);
    free(isql);
  }
  db_unlock();

  res.ok = true;
  res.affected = new_role_id;
  return res;
}

// ========== 软删角色 ==========

db_result_t db_role_delete(const long *role_ids, int count, const char *update_by, long tenant_id) {
  db_result_t res = { 0 };
  if (count <= 0) { res.ok = true; return res; }
  char in_clause[2048];
  char now[32]; utc_now(now, sizeof(now));
  char ten[64];
  db_lock();
  char *e_by = db_escape_dup(update_by ? update_by : "");
  if (!e_by) { db_unlock(); snprintf(res.err, sizeof(res.err), "内存不足"); return res; }
  build_in_clause(in_clause, sizeof(in_clause), role_ids, count);
  tenant_and(ten, sizeof(ten), "sys_role", tenant_id);
  char sql[2400];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_role SET del_flag='2', update_by='%s', update_time='%s' WHERE role_id IN %s%s",
    e_by, now, in_clause, ten);
  long affected = 0;
  bool ok = rl_exec(sql, &affected, false);
  db_unlock();
  free(e_by);
  res.ok = ok;
  res.affected = affected;
  if (!ok) snprintf(res.err, sizeof(res.err), "删除角色失败");
  return res;
}

// ========== 改状态 ==========

db_result_t db_role_change_status(long role_id, const char *status, const char *update_by, long tenant_id) {
  db_result_t res = { 0 };
  char now[32]; utc_now(now, sizeof(now));
  char ten[64];
  db_lock();
  char *e_status = db_escape_dup(status ? status : "");
  char *e_by = db_escape_dup(update_by ? update_by : "");
  if (!e_status || !e_by) { db_unlock(); free(e_status); free(e_by); snprintf(res.err, sizeof(res.err), "内存不足"); return res; }
  tenant_and(ten, sizeof(ten), "sys_role", tenant_id);
  char sql[512];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_role SET status='%s', update_by='%s', update_time='%s' WHERE role_id=%ld%s",
    e_status, e_by, now, role_id, ten);
  long affected = 0;
  bool ok = rl_exec(sql, &affected, false);
  db_unlock();
  free(e_status); free(e_by);
  res.ok = ok;
  res.affected = affected;
  if (!ok) snprintf(res.err, sizeof(res.err), "更改角色状态失败");
  return res;
}

// ========== 分配数据权限（更新 data_scope + 重建 sys_role_dept）==========

db_result_t db_role_data_scope(long role_id, const char *data_scope, int dept_check_strictly,
                               const char *update_by, long tenant_id, const long *dept_ids, int dept_count) {
  db_result_t res = { 0 };
  char now[32]; utc_now(now, sizeof(now));
  char ten[64];
  db_lock();
  char *e_scope = db_escape_dup(data_scope && data_scope[0] ? data_scope : "1");
  char *e_by = db_escape_dup(update_by ? update_by : "");
  if (!e_scope || !e_by) { db_unlock(); free(e_scope); free(e_by); snprintf(res.err, sizeof(res.err), "内存不足"); return res; }
  tenant_and(ten, sizeof(ten), "sys_role", tenant_id);
  int strict = dept_check_strictly ? 1 : 0;

  // 先校验传入的所有部门都属于当前租户（对齐 NestJS：owned.length !== deptIds.length 则拒绝）
  // 并按 deptCheckStrictly 计算最终落库的部门集（strict=排除父级，只留叶子）
  char dten[64];
  tenant_and(dten, sizeof(dten), "sys_dept", tenant_id);
  long final_dept_ids[512];
  int final_dept_count = 0;
  if (dept_count > 0) {
    char in_clause[12288];
    build_in_clause(in_clause, sizeof(in_clause), dept_ids, dept_count);
    // 同租户校验：统计 IN 集合中本租户存在的部门数，不等则含外租户部门，拒绝
    char vsql[12600];
    snprintf(vsql, sizeof(vsql),
      "SELECT COUNT(*) FROM sys_dept WHERE dept_id IN %s AND del_flag='0'%s", in_clause, dten);
    long owned = -1;
    MYSQL_RES *vres = rl_query(vsql);
    if (vres) {
      MYSQL_ROW r = mysql_fetch_row(vres);
      if (r && r[0]) owned = atol(r[0]);
      mysql_free_result(vres);
    }
    if (owned != dept_count) {
      db_unlock();
      free(e_scope); free(e_by);
      snprintf(res.err, sizeof(res.err), "存在不属于当前租户的部门，操作被拒绝");
      return res;
    }
    if (strict) {
      // deptCheckStrictly：排除所有父级（仅保留集合中无后代的节点），对齐 listByIdArrFilter
      char *fsql = malloc(2 * sizeof(in_clause) + 512);
      sprintf(fsql,
        "SELECT dept_id FROM sys_dept WHERE dept_id IN %s AND del_flag='0'%s AND NOT EXISTS "
        "(SELECT 1 FROM sys_dept d2 WHERE d2.del_flag='0' AND d2.dept_id != sys_dept.dept_id "
        "AND d2.dept_id IN %s AND concat('.',d2.mpath) LIKE concat('%%.',sys_dept.dept_id,'.%%'))",
        in_clause, dten, in_clause);
      MYSQL_RES *fres = rl_query(fsql);
      free(fsql);
      if (fres) {
        MYSQL_ROW row;
        while ((row = mysql_fetch_row(fres)) != NULL && final_dept_count < 512)
          if (row[0]) final_dept_ids[final_dept_count++] = atol(row[0]);
        mysql_free_result(fres);
      }
    } else {
      for (int i = 0; i < dept_count && final_dept_count < 512; i++)
        final_dept_ids[final_dept_count++] = dept_ids[i];
    }
  }

  char usql[512];
  snprintf(usql, sizeof(usql),
    "UPDATE sys_role SET data_scope='%s', dept_check_strictly=%d, update_by='%s', update_time='%s' "
    "WHERE role_id=%ld%s", e_scope, strict, e_by, now, role_id, ten);
  if (!rl_exec(usql, NULL, false)) { db_unlock(); free(e_scope); free(e_by); snprintf(res.err, sizeof(res.err), "分配数据权限失败"); return res; }

  // 重建 sys_role_dept
  char dsql[128];
  snprintf(dsql, sizeof(dsql), "DELETE FROM sys_role_dept WHERE role_id=%ld", role_id);
  rl_exec(dsql, NULL, false);
  if (final_dept_count > 0) {
    int cap = 64 + final_dept_count * 24;
    char *isql = malloc(cap);
    int off = snprintf(isql, cap, "INSERT INTO sys_role_dept (role_id, dept_id) VALUES ");
    for (int i = 0; i < final_dept_count; i++)
      off += snprintf(isql + off, cap - off, "%s(%ld,%ld)", i ? "," : "", role_id, final_dept_ids[i]);
    rl_exec(isql, NULL, false);
    free(isql);
  }
  db_unlock();
  free(e_scope); free(e_by);
  res.ok = true;
  return res;
}

// ========== 超管角色判定（role_key='admin' 或 role_id=1）==========

bool db_role_is_super(long role_id) {
  if (role_id == 1) return true;
  // 忽略租户读 role_key（超管锚点保护，对齐 NestJS assertNotSuperAdminRole）
  char sql[160];
  bool super = false;
  db_lock();
  snprintf(sql, sizeof(sql), "SELECT role_key FROM sys_role WHERE role_id=%ld LIMIT 1", role_id);
  MYSQL_RES *res = rl_query(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0] && strcmp(row[0], "admin") == 0) super = true;
    mysql_free_result(res);
  }
  db_unlock();
  return super;
}

// roleKey 在当前租户内(del_flag='0')是否已存在（新增排重，对齐 NestJS findOneBy）。tenant_id<0 不按租户过滤
bool db_role_key_exists(const char *role_key, long tenant_id) {
  if (!role_key || !role_key[0]) return false;
  db_lock();
  char *esc = db_escape_dup(role_key);
  if (!esc) { db_unlock(); return false; }
  char ten[64];
  tenant_and(ten, sizeof(ten), "sys_role", tenant_id);
  char sql[512];
  snprintf(sql, sizeof(sql),
           "SELECT 1 FROM sys_role WHERE role_key='%s' AND del_flag='0'%s LIMIT 1", esc, ten);
  free(esc);
  bool exists = false;
  MYSQL_RES *res = rl_query(sql);
  if (res) {
    if (mysql_fetch_row(res)) exists = true;
    mysql_free_result(res);
  }
  db_unlock();
  return exists;
}

// 更新场景：排除自身 role_id 的 roleKey 唯一校验（防把当前角色改成与他人相同的权限字符）
bool db_role_key_exists_excluding(const char *role_key, long tenant_id, long exclude_role_id) {
  if (!role_key || !role_key[0]) return false;
  db_lock();
  char *esc = db_escape_dup(role_key);
  if (!esc) { db_unlock(); return false; }
  char ten[64];
  tenant_and(ten, sizeof(ten), "sys_role", tenant_id);
  char sql[512];
  snprintf(sql, sizeof(sql),
           "SELECT 1 FROM sys_role WHERE role_key='%s' AND del_flag='0' AND role_id<>%ld%s LIMIT 1", esc, exclude_role_id, ten);
  free(esc);
  bool exists = false;
  MYSQL_RES *res = rl_query(sql);
  if (res) {
    if (mysql_fetch_row(res)) exists = true;
    mysql_free_result(res);
  }
  db_unlock();
  return exists;
}
// 对齐 server_cpp UserService::list 的 roleId+reverse 分支（主表 user，关联 dept）

char *db_role_alloc_user_list_json(long role_id, bool reverse, const char *user_name,
                                   const char *phonenumber, long tenant_id, int page_num, int page_size) {
  char where[1024];
  char from[1024];
  int woff = 0, foff = 0;
  char ten[64];
  db_lock();
  tenant_and(ten, sizeof(ten), "user", tenant_id);

  foff += snprintf(from + foff, sizeof(from) - foff,
    " FROM sys_user user LEFT JOIN sys_dept dept ON dept.dept_id = user.dept_dept_id ");
  { int _n = snprintf(where + woff, sizeof(where) - woff, " WHERE user.del_flag='0'%s", ten); if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; } }
  if (user_name && user_name[0]) {
    char *esc = db_escape_dup(user_name);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND user.user_name LIKE '%%%s%%'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (phonenumber && phonenumber[0]) {
    char *esc = db_escape_dup(phonenumber);
    if (esc) {
      int _n = snprintf(where + woff, sizeof(where) - woff, " AND user.phonenumber LIKE '%%%s%%'", esc);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (!reverse) {
    // 已分配：inner join sys_user_role 锚定该角色
    foff += snprintf(from + foff, sizeof(from) - foff,
      "INNER JOIN sys_user_role ur ON ur.user_id = user.user_id INNER JOIN sys_role role ON role.role_id = ur.role_id "
      "AND role.role_id = %ld AND role.del_flag='0' ", role_id);
  } else {
    // 未分配：NOT IN 该角色已绑定用户
    { int _n = snprintf(where + woff, sizeof(where) - woff,
      " AND user.user_id NOT IN (SELECT u2.user_id FROM sys_user u2 LEFT JOIN sys_user_role ur2 ON ur2.user_id = u2.user_id "
      "LEFT JOIN sys_role role2 ON role2.role_id = ur2.role_id WHERE role2.role_id = %ld)", role_id);
      if (_n > 0) { woff += _n; if (woff >= (int)sizeof(where)) woff = (int)sizeof(where) - 1; } }
  }

  long total = 0;
  char csql[2200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(DISTINCT user.user_id)%s%s", from, where);
  MYSQL_RES *cres = rl_query(csql);
  if (cres) {
    MYSQL_ROW r = mysql_fetch_row(cres);
    if (r && r[0]) total = atol(r[0]);
    mysql_free_result(cres);
  }

  int pn = page_num > 0 ? page_num : 1;
  int ps = page_size > 0 ? page_size : 10;
  int skip = (pn - 1) * ps;
  char sql[2400];
  snprintf(sql, sizeof(sql),
    "SELECT user.user_id, user.user_name, user.nick_name, user.email, user.phonenumber, user.sex, user.avatar, "
    "user.status, user.create_time, user.dept_dept_id, dept.dept_name AS dept_name%s%s "
    "GROUP BY user.user_id ORDER BY user.create_time ASC LIMIT %d, %d", from, where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = rl_query(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "userId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "userName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "nickName", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "email", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "phonenumber", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "sex", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "avatar", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "status", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "createTime", row[8] ? row[8] : "");
      if (row[9]) {
        cJSON_AddNumberToObject(o, "deptId", (double)atol(row[9]));
        cJSON *dept = cJSON_CreateObject();
        cJSON_AddNumberToObject(dept, "deptId", (double)atol(row[9]));
        cJSON_AddStringToObject(dept, "deptName", row[10] ? row[10] : "");
        cJSON_AddItemToObject(o, "dept", dept);
      }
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

// ========== 取消用户角色授权（DELETE sys_user_role）==========

db_result_t db_role_cancel_users(long role_id, const long *user_ids, int count, long tenant_id) {
  (void)tenant_id;  // 同租户校验在 handler 层做；删除按 role_id + user_id 精确匹配
  db_result_t res = { 0 };
  if (count <= 0) { res.ok = true; return res; }
  char in_clause[2048];
  db_lock();
  build_in_clause(in_clause, sizeof(in_clause), user_ids, count);
  char sql[2200];
  snprintf(sql, sizeof(sql),
    "DELETE FROM sys_user_role WHERE role_id=%ld AND user_id IN %s", role_id, in_clause);
  long affected = 0;
  bool ok = rl_exec(sql, &affected, false);
  db_unlock();
  res.ok = ok;
  res.affected = affected;
  if (!ok) snprintf(res.err, sizeof(res.err), "取消授权失败");
  return res;
}

// ========== 给角色加用户（INSERT sys_user_role 一条多值）==========

db_result_t db_role_select_users(long role_id, const long *user_ids, int count, long tenant_id) {
  (void)tenant_id;  // 同租户校验在 handler 层做
  db_result_t res = { 0 };
  if (count <= 0) { res.ok = true; return res; }
  int cap = 64 + count * 24;
  char *sql = malloc(cap);
  db_lock();
  int off = snprintf(sql, cap, "INSERT INTO sys_user_role (user_id, role_id) VALUES ");
  for (int i = 0; i < count; i++)
    off += snprintf(sql + off, cap - off, "%s(%ld,%ld)", i ? "," : "", user_ids[i], role_id);
  long affected = 0;
  bool ok = rl_exec(sql, &affected, false);
  db_unlock();
  free(sql);
  res.ok = ok;
  res.affected = affected;
  if (!ok) snprintf(res.err, sizeof(res.err), "分配用户失败");
  return res;
}

// ========== 角色下所有用户 id（缓存失效用）==========
// db_user_ids_by_roles 归属用户模块（db_user.c 实现，db_rbac.h「用户」段声明），本文件直接调用，不重复实现

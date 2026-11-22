// sys_user RBAC CRUD 查询实现（db_rbac.h 的用户部分）
// 与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）。表间关联程序做、无外键
// 软删 del_flag '0'存在/'2'删除；关联表 sys_user_role/sys_user_post 用 delete+insert
// 用户输入一律 db_escape 转义；程序数据（id 数组）直接拼。列名/逻辑逐字对齐 NestJS sys_user.service.ts
#include "common/db_rbac.h"
#include "common/db_internal.h"
#include "common/log.h"

#include <mysql/mysql.h>
#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// ===== 内部小工具（调用方持锁）=====

// 执行 SELECT，返回结果集（调用方 mysql_free_result）。失败打印并返回 NULL
static MYSQL_RES *q(const char *sql) {
  if (mysql_query(db_conn(), sql) != 0) {
    log_error("db_user", "查询失败: %s\nSQL: %s", mysql_error(db_conn()), sql);
    return NULL;
  }
  return mysql_store_result(db_conn());
}

// 执行非 SELECT（INSERT/UPDATE/DELETE）。成功返回 true。调用方持锁
static bool exec(const char *sql) {
  if (mysql_query(db_conn(), sql) != 0) {
    log_error("db_user", "执行失败: %s\nSQL: %s", mysql_error(db_conn()), sql);
    return false;
  }
  return true;
}

// UTC now → "YYYY-MM-DD HH:MM:SS"（进程恒 UTC，对齐「DB 始终存 UTC」）
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tm_utc;
  gmtime_r(&t, &tm_utc);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tm_utc);
}

// 租户过滤片段：tenant_id<0 不过滤；alias 可空（单表用裸列名）
static void tenant_and(char *buf, int size, const char *alias, long tenant_id) {
  if (tenant_id < 0) { buf[0] = '\0'; return; }
  if (alias && alias[0]) snprintf(buf, size, " AND %s.tenant_id = %ld", alias, tenant_id);
  else snprintf(buf, size, " AND tenant_id = %ld", tenant_id);
}

// 程序 id 数组 → "(1,2,3)"；count<=0 时写 "(0)"（防空 IN 语法错，0 不会命中真实主键）
static void in_clause(char *buf, int size, const long *ids, int count) {
  int off = 0;
  off += snprintf(buf + off, size - off, "(");
  if (count <= 0) { snprintf(buf + off, size - off, "0)"); return; }
  for (int i = 0; i < count; i++) off += snprintf(buf + off, size - off, "%s%ld", i ? "," : "", ids[i]);
  snprintf(buf + off, size - off, ")");
}

// 任一 role_id 是超管角色（role_key='admin' 或 role_id=1）→ true。调用方持锁
// 对齐 NestJS assertNoSuperAdminRole（忽略租户读，防绕过角色锚点）
static bool any_super_role(const long *role_ids, int count) {
  if (count <= 0) return false;
  char in_buf[1024];
  in_clause(in_buf, sizeof(in_buf), role_ids, count);
  char sql[1200];
  snprintf(sql, sizeof(sql),
    "SELECT 1 FROM sys_role WHERE (role_key = 'admin' OR role_id = 1) AND role_id IN %s LIMIT 1", in_buf);
  MYSQL_RES *res = q(sql);
  bool hit = false;
  if (res) { hit = mysql_fetch_row(res) != NULL; mysql_free_result(res); }
  return hit;
}

// dept_id 是否属当前租户（对齐 resolveDept→deptService.findById：仅 tenantWhere，无 del_flag 过滤）。调用方持锁
static bool dept_belongs_tenant(long dept_id, long tenant_id) {
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char sql[256];
  snprintf(sql, sizeof(sql), "SELECT 1 FROM sys_dept WHERE dept_id = %ld%s LIMIT 1", dept_id, ta);
  MYSQL_RES *res = q(sql);
  bool ok = false;
  if (res) { ok = mysql_fetch_row(res) != NULL; mysql_free_result(res); }
  return ok;
}

// 岗位 id 全部属当前租户（对齐 resolvePosts：listByIdArr 命中数须等于入参数，否则含外租户岗位）。调用方持锁
static bool posts_all_in_tenant(const long *post_ids, int count, long tenant_id) {
  if (count <= 0) return true;
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char in_buf[1024];
  in_clause(in_buf, sizeof(in_buf), post_ids, count);
  char sql[1280];
  snprintf(sql, sizeof(sql), "SELECT COUNT(DISTINCT post_id) FROM sys_post WHERE post_id IN %s%s", in_buf, ta);
  MYSQL_RES *res = q(sql);
  long n = -1;
  if (res) { MYSQL_ROW row = mysql_fetch_row(res); if (row && row[0]) n = atol(row[0]); mysql_free_result(res); }
  return n == count;
}

// 角色 id 全部属当前租户（对齐 resolveRoles：listRolesByIds del_flag='0' 命中数须等于入参数）。调用方持锁
static bool roles_all_in_tenant(const long *role_ids, int count, long tenant_id) {
  if (count <= 0) return true;
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char in_buf[1024];
  in_clause(in_buf, sizeof(in_buf), role_ids, count);
  char sql[1280];
  snprintf(sql, sizeof(sql), "SELECT COUNT(DISTINCT role_id) FROM sys_role WHERE del_flag='0' AND role_id IN %s%s", in_buf, ta);
  MYSQL_RES *res = q(sql);
  long n = -1;
  if (res) { MYSQL_ROW row = mysql_fetch_row(res); if (row && row[0]) n = atol(row[0]); mysql_free_result(res); }
  return n == count;
}

// 重建用户的岗位/角色关联（delete+insert，一条多值）。调用方持锁 + 在事务中
static void rewrite_roles_posts(long user_id, const long *role_ids, int role_count,
                                const long *post_ids, int post_count) {
  char sql[4096];
  snprintf(sql, sizeof(sql), "DELETE FROM sys_user_post WHERE user_id = %ld", user_id);
  exec(sql);
  snprintf(sql, sizeof(sql), "DELETE FROM sys_user_role WHERE user_id = %ld", user_id);
  exec(sql);
  if (post_count > 0) {
    int off = snprintf(sql, sizeof(sql), "INSERT INTO sys_user_post (user_id, post_id) VALUES ");
    for (int i = 0; i < post_count; i++)
      off += snprintf(sql + off, sizeof(sql) - off, "%s(%ld,%ld)", i ? "," : "", user_id, post_ids[i]);
    exec(sql);
  }
  if (role_count > 0) {
    int off = snprintf(sql, sizeof(sql), "INSERT INTO sys_user_role (user_id, role_id) VALUES ");
    for (int i = 0; i < role_count; i++)
      off += snprintf(sql + off, sizeof(sql) - off, "%s(%ld,%ld)", i ? "," : "", user_id, role_ids[i]);
    exec(sql);
  }
}

// ===== JSON 行构建（调用方持锁）=====

// 单用户完整信息对象（含 deptId/dept/roles/posts），对齐 userAllInfo。无则返回 NULL
static cJSON *build_user_all_info(long user_id, long tenant_id) {
  char ta[64];
  tenant_and(ta, sizeof(ta), "u", tenant_id);
  char sql[1024];
  snprintf(sql, sizeof(sql),
    "SELECT u.user_id, u.user_name, u.nick_name, u.email, u.phonenumber, u.sex, u.avatar, u.status, "
    "u.create_time, u.remark, u.dept_dept_id, d.dept_id, d.dept_name "
    "FROM sys_user u LEFT JOIN sys_dept d ON d.dept_id = u.dept_dept_id AND d.del_flag='0' "
    "WHERE u.user_id = %ld%s LIMIT 1", user_id, ta);
  MYSQL_RES *res = q(sql);
  if (!res) return NULL;
  MYSQL_ROW row = mysql_fetch_row(res);
  if (!row) { mysql_free_result(res); return NULL; }
  cJSON *u = cJSON_CreateObject();
  cJSON_AddNumberToObject(u, "userId", row[0] ? (double)atol(row[0]) : 0);
  cJSON_AddStringToObject(u, "userName", row[1] ? row[1] : "");
  cJSON_AddStringToObject(u, "nickName", row[2] ? row[2] : "");
  cJSON_AddStringToObject(u, "email", row[3] ? row[3] : "");
  cJSON_AddStringToObject(u, "phonenumber", row[4] ? row[4] : "");
  cJSON_AddStringToObject(u, "sex", row[5] ? row[5] : "");
  cJSON_AddStringToObject(u, "avatar", row[6] ? row[6] : "");
  cJSON_AddStringToObject(u, "status", row[7] ? row[7] : "");
  cJSON_AddStringToObject(u, "createTime", row[8] ? row[8] : "");
  cJSON_AddStringToObject(u, "remark", row[9] ? row[9] : "");
  if (row[10]) {
    cJSON_AddNumberToObject(u, "deptId", (double)atol(row[10]));
    if (row[11]) {
      cJSON *dept = cJSON_CreateObject();
      cJSON_AddNumberToObject(dept, "deptId", (double)atol(row[11]));
      cJSON_AddStringToObject(dept, "deptName", row[12] ? row[12] : "");
      cJSON_AddItemToObject(u, "dept", dept);
    }
  }
  mysql_free_result(res);

  // 角色对象数组
  cJSON *roles = cJSON_CreateArray();
  tenant_and(ta, sizeof(ta), "r", tenant_id);
  snprintf(sql, sizeof(sql),
    "SELECT r.role_id, r.role_name, r.role_key FROM sys_role r "
    "INNER JOIN sys_user_role ur ON ur.role_id = r.role_id "
    "WHERE ur.user_id = %ld AND r.del_flag='0'%s", user_id, ta);
  res = q(sql);
  if (res) {
    MYSQL_ROW r2;
    while ((r2 = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "roleId", r2[0] ? (double)atol(r2[0]) : 0);
      cJSON_AddStringToObject(o, "roleName", r2[1] ? r2[1] : "");
      cJSON_AddStringToObject(o, "roleKey", r2[2] ? r2[2] : "");
      cJSON_AddItemToArray(roles, o);
    }
    mysql_free_result(res);
  }
  cJSON_AddItemToObject(u, "roles", roles);

  // 岗位对象数组
  cJSON *posts = cJSON_CreateArray();
  tenant_and(ta, sizeof(ta), "p", tenant_id);
  snprintf(sql, sizeof(sql),
    "SELECT p.post_id, p.post_name, p.post_code FROM sys_post p "
    "INNER JOIN sys_user_post up ON up.post_id = p.post_id "
    "WHERE up.user_id = %ld%s", user_id, ta);
  res = q(sql);
  if (res) {
    MYSQL_ROW r2;
    while ((r2 = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "postId", r2[0] ? (double)atol(r2[0]) : 0);
      cJSON_AddStringToObject(o, "postName", r2[1] ? r2[1] : "");
      cJSON_AddStringToObject(o, "postCode", r2[2] ? r2[2] : "");
      cJSON_AddItemToArray(posts, o);
    }
    mysql_free_result(res);
  }
  cJSON_AddItemToObject(u, "posts", posts);
  return u;
}

// 全量角色下拉（listAllRoles），对齐 RoleService.list 无筛选口径。调用方持锁
static cJSON *build_all_roles(long tenant_id) {
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char sql[512];
  snprintf(sql, sizeof(sql),
    "SELECT role_id, role_name, role_key, role_sort, status, create_by, create_time, remark "
    "FROM sys_role WHERE del_flag='0'%s ORDER BY role_sort ASC, create_time ASC", ta);
  cJSON *arr = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "roleId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "roleName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "roleKey", row[2] ? row[2] : "");
      cJSON_AddNumberToObject(o, "roleSort", row[3] ? (double)atol(row[3]) : 0);
      cJSON_AddStringToObject(o, "status", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "createBy", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "createTime", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "remark", row[7] ? row[7] : "");
      cJSON_AddItemToArray(arr, o);
    }
    mysql_free_result(res);
  }
  return arr;
}

// 全量岗位下拉，对齐 PostService.list 无筛选口径。调用方持锁
static cJSON *build_all_posts(long tenant_id) {
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char sql[512];
  snprintf(sql, sizeof(sql),
    "SELECT post_id, post_code, post_name, post_sort, status, create_by, create_time, remark "
    "FROM sys_post WHERE 1=1%s ORDER BY post_sort ASC", ta);
  cJSON *arr = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "postId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "postCode", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "postName", row[2] ? row[2] : "");
      cJSON_AddNumberToObject(o, "postSort", row[3] ? (double)atol(row[3]) : 0);
      cJSON_AddStringToObject(o, "status", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "createBy", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "createTime", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "remark", row[7] ? row[7] : "");
      cJSON_AddItemToArray(arr, o);
    }
    mysql_free_result(res);
  }
  return arr;
}

// ===== 导出查询 =====

char *db_user_list_json(const char *user_name, const char *phonenumber, const char *status,
                        long dept_id, const char *begin_utc, const char *end_utc,
                        const char *data_scope_sql, long tenant_id,
                        int page_num, int page_size) {
  db_lock();
  // 转义用户输入（含 Like 通配，整串转义后再拼）
  char esc_name[128] = "", esc_phone[64] = "", esc_status[8] = "", esc_begin[64] = "", esc_end[64] = "";
  if (user_name && user_name[0]) db_escape(esc_name, user_name);
  if (phonenumber && phonenumber[0]) db_escape(esc_phone, phonenumber);
  if (status && status[0]) db_escape(esc_status, status);
  if (begin_utc && begin_utc[0]) db_escape(esc_begin, begin_utc);
  if (end_utc && end_utc[0]) db_escape(esc_end, end_utc);

  // Target-user data scope must not depend on the creator's current account.
  char from[1024];
  int fo = snprintf(from, sizeof(from),
    " FROM sys_user su ");
  if (dept_id > 0) {
    snprintf(from + fo, sizeof(from) - fo,
      "INNER JOIN sys_dept dept ON dept.dept_id = su.dept_dept_id AND concat('.',dept.mpath) like '%%.%ld.%%' ",
      dept_id);
  } else {
    snprintf(from + fo, sizeof(from) - fo, "LEFT JOIN sys_dept dept ON dept.dept_id = su.dept_dept_id ");
  }

  char where[2560];
  int wo = snprintf(where, sizeof(where), " WHERE su.del_flag = '0'");
  if (esc_name[0]) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND su.user_name LIKE '%%%s%%'", esc_name); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (esc_phone[0]) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND su.phonenumber LIKE '%%%s%%'", esc_phone); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (esc_status[0]) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND su.status = '%s'", esc_status); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (esc_begin[0]) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND su.create_time >= '%s'", esc_begin); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (esc_end[0]) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND su.create_time <= '%s'", esc_end); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (tenant_id >= 0) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND su.tenant_id = %ld", tenant_id); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }
  if (data_scope_sql && data_scope_sql[0]) { int _n = snprintf(where + wo, sizeof(where) - wo, " AND %s", data_scope_sql); if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; } }

  // total（DISTINCT 主键，inner join 可能放大）
  char sql[4096];
  long total = 0;
  snprintf(sql, sizeof(sql), "SELECT COUNT(DISTINCT su.user_id) AS total%s%s", from, where);
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) total = atol(row[0]);
    mysql_free_result(res);
  }

  // rows
  int so = snprintf(sql, sizeof(sql),
    "SELECT su.user_id, su.user_name, su.nick_name, su.email, su.phonenumber, su.sex, su.avatar, "
    "su.status, su.create_time, su.remark, su.dept_dept_id, dept.dept_name%s%s "
    "GROUP BY su.user_id ORDER BY su.create_time ASC", from, where);
  if (page_size > 0) {
    long skip = (long)(page_num > 0 ? page_num - 1 : 0) * page_size;
    snprintf(sql + so, sizeof(sql) - so, " LIMIT %ld, %d", skip, page_size);
  }
  cJSON *rows = cJSON_CreateArray();
  res = q(sql);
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
      cJSON_AddStringToObject(o, "remark", row[9] ? row[9] : "");
      if (row[10]) {
        cJSON_AddNumberToObject(o, "deptId", (double)atol(row[10]));
        cJSON *dept = cJSON_CreateObject();
        cJSON_AddNumberToObject(dept, "deptId", (double)atol(row[10]));
        cJSON_AddStringToObject(dept, "deptName", row[11] ? row[11] : "");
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

bool db_user_name_exists(const char *user_name, long tenant_id, long exclude_user_id) {
  if (!user_name || !user_name[0]) return false;
  db_lock();
  char esc[128];
  db_escape(esc, user_name);
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char sql[512];
  snprintf(sql, sizeof(sql),
    "SELECT user_id FROM sys_user WHERE user_name = '%s' AND del_flag = '0'%s", esc, ta);
  MYSQL_RES *res = q(sql);
  bool exists = false;
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      if (row[0] && atol(row[0]) != exclude_user_id) { exists = true; break; }
    }
    mysql_free_result(res);
  }
  db_unlock();
  return exists;
}

char *db_user_info_json(long user_id, long tenant_id, const char *data_scope_sql) {
  db_lock();
  char ta[64], sql[4096];
  tenant_and(ta, sizeof(ta), "su", tenant_id);
  snprintf(sql, sizeof(sql),
    "SELECT su.user_id FROM sys_user su LEFT JOIN sys_dept dept ON dept.dept_id=su.dept_dept_id "
    "WHERE su.user_id=%ld AND su.del_flag='0'%s%s%s LIMIT 1", user_id, ta,
    data_scope_sql && data_scope_sql[0] ? " AND " : "",
    data_scope_sql ? data_scope_sql : "");
  MYSQL_RES *visible = q(sql);
  bool allowed = visible && mysql_num_rows(visible) > 0;
  if (visible) mysql_free_result(visible);
  if (!allowed) { db_unlock(); return NULL; }
  cJSON *user = build_user_all_info(user_id, tenant_id);
  cJSON *posts = build_all_posts(tenant_id);
  cJSON *roles = build_all_roles(tenant_id);
  db_unlock();

  cJSON *data = cJSON_CreateObject();
  cJSON *post_ids = cJSON_CreateArray();
  cJSON *role_ids = cJSON_CreateArray();
  if (user) {
    cJSON *up = cJSON_GetObjectItem(user, "posts");
    cJSON *ur = cJSON_GetObjectItem(user, "roles");
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, up) { cJSON *id = cJSON_GetObjectItem(it, "postId"); if (id) cJSON_AddItemToArray(post_ids, cJSON_CreateNumber(id->valuedouble)); }
    cJSON_ArrayForEach(it, ur) { cJSON *id = cJSON_GetObjectItem(it, "roleId"); if (id) cJSON_AddItemToArray(role_ids, cJSON_CreateNumber(id->valuedouble)); }
    cJSON_AddItemToObject(data, "user", user);
  }
  cJSON_AddItemToObject(data, "postIds", post_ids);
  cJSON_AddItemToObject(data, "roleIds", role_ids);
  cJSON_AddItemToObject(data, "posts", posts);
  cJSON_AddItemToObject(data, "roles", roles);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

char *db_user_options_json(long tenant_id) {
  db_lock();
  cJSON *posts = build_all_posts(tenant_id);
  cJSON *roles = build_all_roles(tenant_id);
  db_unlock();
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "posts", posts);
  cJSON_AddItemToObject(data, "roles", roles);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

char *db_user_profile_json(long user_id, long tenant_id) {
  db_lock();
  cJSON *user = build_user_all_info(user_id, tenant_id);
  db_unlock();
  cJSON *data = cJSON_CreateObject();
  // postGroup/roleGroup：用 、 连接名称
  char post_group[512] = "", role_group[512] = "";
  if (user) {
    cJSON *up = cJSON_GetObjectItem(user, "posts");
    cJSON *ur = cJSON_GetObjectItem(user, "roles");
    cJSON *it = NULL; int first = 1;
    cJSON_ArrayForEach(it, up) {
      cJSON *n = cJSON_GetObjectItem(it, "postName");
      if (cJSON_IsString(n)) { strncat(post_group, first ? "" : "、", sizeof(post_group) - strlen(post_group) - 1); strncat(post_group, n->valuestring, sizeof(post_group) - strlen(post_group) - 1); first = 0; }
    }
    first = 1;
    cJSON_ArrayForEach(it, ur) {
      cJSON *n = cJSON_GetObjectItem(it, "roleName");
      if (cJSON_IsString(n)) { strncat(role_group, first ? "" : "、", sizeof(role_group) - strlen(role_group) - 1); strncat(role_group, n->valuestring, sizeof(role_group) - strlen(role_group) - 1); first = 0; }
    }
    cJSON_AddItemToObject(data, "user", user);
  }
  cJSON_AddStringToObject(data, "postGroup", post_group);
  cJSON_AddStringToObject(data, "roleGroup", role_group);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

db_result_t db_user_update_profile(long user_id, const char *nick_name, const char *phonenumber,
                                   const char *email, const char *sex, long tenant_id) {
  db_result_t r = { 0 };
  db_lock();
  char e_nick[128] = "", e_phone[64] = "", e_email[128] = "", e_sex[8] = "";
  if (nick_name) db_escape(e_nick, nick_name);
  if (phonenumber) db_escape(e_phone, phonenumber);
  if (email) db_escape(e_email, email);
  if (sex) snprintf(e_sex, sizeof(e_sex), "%s", strcmp(sex, "1") == 0 ? "1" : (strcmp(sex, "2") == 0 ? "2" : "0"));
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char now[32];
  utc_now(now, sizeof(now));
  char sql[1024];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_user SET nick_name='%s', phonenumber=NULLIF('%s',''), email=NULLIF('%s',''), sex='%s', "
    "update_time='%s' WHERE user_id = %ld%s", e_nick, e_phone, e_email, e_sex[0] ? e_sex : "0", now, user_id, ta);
  r.ok = exec(sql);
  if (r.ok) r.affected = (long)mysql_affected_rows(db_conn());
  db_unlock();
  return r;
}

// 更新个人头像（仅 avatar 列），按 user_id + 租户过滤
db_result_t db_user_update_avatar(long user_id, const char *avatar, long tenant_id) {
  db_result_t r = { 0 };
  db_lock();
  char e_avatar[512];
  db_escape(e_avatar, avatar ? avatar : "");
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char now[32];
  utc_now(now, sizeof(now));
  char sql[768];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_user SET avatar='%s', update_time='%s' WHERE user_id = %ld%s",
    e_avatar, now, user_id, ta);
  r.ok = exec(sql);
  if (r.ok) r.affected = (long)mysql_affected_rows(db_conn());
  db_unlock();
  return r;
}

db_result_t db_user_self_pwd(long user_id, const char *password_hash, long tenant_id) {
  db_result_t r = { 0 };
  db_lock();
  char e_hash[256];
  db_escape(e_hash, password_hash ? password_hash : "");
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char now[32];
  utc_now(now, sizeof(now));
  char sql[640];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_user SET password='%s', salt='', update_time='%s' WHERE user_id = %ld%s",
    e_hash, now, user_id, ta);
  r.ok = exec(sql);
  if (r.ok) r.affected = (long)mysql_affected_rows(db_conn());
  db_unlock();
  return r;
}

bool db_user_password(long user_id, long tenant_id, char *out, int out_size) {
  db_lock();
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char sql[256];
  snprintf(sql, sizeof(sql), "SELECT password FROM sys_user WHERE user_id = %ld%s LIMIT 1", user_id, ta);
  MYSQL_RES *res = q(sql);
  bool found = false;
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) { snprintf(out, out_size, "%s", row[0] ? row[0] : ""); found = true; }
    mysql_free_result(res);
  }
  db_unlock();
  return found;
}

db_result_t db_user_add(const char *user_name, const char *nick_name, const char *password_hash,
                        const char *email, const char *phonenumber, const char *sex,
                        const char *status, const char *remark, long dept_id,
                        const char *create_by, long tenant_id,
                        const long *post_ids, int post_count, const long *role_ids, int role_count) {
  db_result_t r = { 0 };
  db_lock();
  if (any_super_role(role_ids, role_count)) {
    snprintf(r.err, sizeof(r.err), "超级管理员角色不允许通过该接口分配");
    db_unlock();
    return r;
  }
  // 归属校验：部门/岗位/角色须属当前租户（对齐 resolveDept/resolvePosts/resolveRoles）
  if (dept_id > 0 && !dept_belongs_tenant(dept_id, tenant_id)) {
    snprintf(r.err, sizeof(r.err), "部门不存在或不属于当前租户");
    db_unlock();
    return r;
  }
  if (!posts_all_in_tenant(post_ids, post_count, tenant_id)) {
    snprintf(r.err, sizeof(r.err), "存在不属于当前租户的岗位，操作被拒绝");
    db_unlock();
    return r;
  }
  if (!roles_all_in_tenant(role_ids, role_count, tenant_id)) {
    snprintf(r.err, sizeof(r.err), "存在不属于当前租户的角色，操作被拒绝");
    db_unlock();
    return r;
  }
  char e_name[128], e_nick[128], e_hash[256], e_email[128] = "", e_phone[64] = "", e_sex[8] = "", e_status[8] = "", e_remark[600] = "", e_by[128];
  db_escape(e_name, user_name ? user_name : "");
  db_escape(e_nick, nick_name ? nick_name : "");
  db_escape(e_hash, password_hash ? password_hash : "");
  if (email) db_escape(e_email, email);
  if (phonenumber) db_escape(e_phone, phonenumber);
  if (sex) snprintf(e_sex, sizeof(e_sex), "%s", strcmp(sex, "1") == 0 ? "1" : (strcmp(sex, "2") == 0 ? "2" : "0"));
  if (status) snprintf(e_status, sizeof(e_status), "%s", strcmp(status, "1") == 0 ? "1" : "0");
  if (remark) db_escape(e_remark, remark);
  db_escape(e_by, create_by ? create_by : "");
  char now[32];
  utc_now(now, sizeof(now));
  char dept_col[24];
  if (dept_id > 0) snprintf(dept_col, sizeof(dept_col), "%ld", dept_id); else snprintf(dept_col, sizeof(dept_col), "NULL");
  long tcol = tenant_id < 0 ? 0 : tenant_id;

  if (!exec("START TRANSACTION")) { db_unlock(); return r; }
  char sql[2048];
  snprintf(sql, sizeof(sql),
    "INSERT INTO sys_user (user_name, nick_name, user_type, email, phonenumber, sex, avatar, password, salt, "
    "status, del_flag, login_ip, allow_multi_session, dept_dept_id, tenant_id, create_by, update_by, "
    "create_time, update_time, remark) VALUES "
    "('%s','%s','00',NULLIF('%s',''),NULLIF('%s',''),'%s','','%s','','%s','0','',0,%s,%ld,'%s','%s','%s','%s','%s')",
    e_name, e_nick, e_email, e_phone, e_sex[0] ? e_sex : "0", e_hash, e_status[0] ? e_status : "0",
    dept_col, tcol, e_by, e_by, now, now, e_remark);
  if (!exec(sql)) { exec("ROLLBACK"); db_unlock(); return r; }
  long user_id = (long)mysql_insert_id(db_conn());
  rewrite_roles_posts(user_id, role_ids, role_count, post_ids, post_count);
  exec("COMMIT");
  r.ok = true;
  r.affected = user_id;
  db_unlock();
  return r;
}

db_result_t db_user_update(long user_id, const char *nick_name, const char *email,
                           const char *phonenumber, const char *sex, const char *status,
                           const char *remark, long dept_id, const char *update_by, long tenant_id,
                           const long *post_ids, int post_count, const long *role_ids, int role_count) {
  db_result_t r = { 0 };
  db_lock();
  if (any_super_role(role_ids, role_count)) {
    snprintf(r.err, sizeof(r.err), "超级管理员角色不允许通过该接口分配");
    db_unlock();
    return r;
  }
  // 归属校验：部门/岗位/角色须属当前租户（对齐 resolveDept/resolvePosts/resolveRoles）
  if (dept_id > 0 && !dept_belongs_tenant(dept_id, tenant_id)) {
    snprintf(r.err, sizeof(r.err), "部门不存在或不属于当前租户");
    db_unlock();
    return r;
  }
  if (!posts_all_in_tenant(post_ids, post_count, tenant_id)) {
    snprintf(r.err, sizeof(r.err), "存在不属于当前租户的岗位，操作被拒绝");
    db_unlock();
    return r;
  }
  if (!roles_all_in_tenant(role_ids, role_count, tenant_id)) {
    snprintf(r.err, sizeof(r.err), "存在不属于当前租户的角色，操作被拒绝");
    db_unlock();
    return r;
  }
  char e_nick[128] = "", e_email[128] = "", e_phone[64] = "", e_sex[8] = "", e_status[8] = "", e_remark[600] = "", e_by[128];
  if (nick_name) db_escape(e_nick, nick_name);
  if (email) db_escape(e_email, email);
  if (phonenumber) db_escape(e_phone, phonenumber);
  if (sex) snprintf(e_sex, sizeof(e_sex), "%s", strcmp(sex, "1") == 0 ? "1" : (strcmp(sex, "2") == 0 ? "2" : "0"));
  if (status) snprintf(e_status, sizeof(e_status), "%s", strcmp(status, "1") == 0 ? "1" : "0");
  if (remark) db_escape(e_remark, remark);
  db_escape(e_by, update_by ? update_by : "");
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char now[32];
  utc_now(now, sizeof(now));
  char dept_col[24];
  if (dept_id > 0) snprintf(dept_col, sizeof(dept_col), "%ld", dept_id); else snprintf(dept_col, sizeof(dept_col), "NULL");

  if (!exec("START TRANSACTION")) { db_unlock(); return r; }
  char sql[1536];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_user SET nick_name='%s', email=NULLIF('%s',''), phonenumber=NULLIF('%s',''), sex='%s', "
    "status='%s', dept_dept_id=%s, remark='%s', update_by='%s', update_time='%s' WHERE user_id = %ld%s",
    e_nick, e_email, e_phone, e_sex[0] ? e_sex : "0", e_status[0] ? e_status : "0", dept_col,
    e_remark, e_by, now, user_id, ta);
  if (!exec(sql)) { exec("ROLLBACK"); db_unlock(); return r; }
  rewrite_roles_posts(user_id, role_ids, role_count, post_ids, post_count);
  exec("COMMIT");
  r.ok = true;
  db_unlock();
  return r;
}

db_result_t db_user_delete(const long *user_ids, int count, const char *update_by, long tenant_id) {
  db_result_t r = { 0 };
  if (count <= 0) { r.ok = true; return r; }
  db_lock();
  char e_by[128];
  db_escape(e_by, update_by ? update_by : "");
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char now[32];
  utc_now(now, sizeof(now));
  char in_buf[2048];
  in_clause(in_buf, sizeof(in_buf), user_ids, count);
  char sql[2560];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_user SET del_flag='2', update_by='%s', update_time='%s' WHERE user_id IN %s%s",
    e_by, now, in_buf, ta);
  r.ok = exec(sql);
  if (r.ok) r.affected = (long)mysql_affected_rows(db_conn());
  db_unlock();
  return r;
}

db_result_t db_user_reset_pwd(long user_id, const char *password_hash, const char *update_by, long tenant_id) {
  db_result_t r = { 0 };
  db_lock();
  char e_hash[256], e_by[128];
  db_escape(e_hash, password_hash ? password_hash : "");
  db_escape(e_by, update_by ? update_by : "");
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char now[32];
  utc_now(now, sizeof(now));
  char sql[768];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_user SET password='%s', salt='', update_by='%s', update_time='%s' WHERE user_id = %ld%s",
    e_hash, e_by, now, user_id, ta);
  r.ok = exec(sql);
  if (r.ok) r.affected = (long)mysql_affected_rows(db_conn());
  db_unlock();
  return r;
}

db_result_t db_user_change_status(long user_id, const char *status, const char *update_by, long tenant_id) {
  db_result_t r = { 0 };
  db_lock();
  char e_status[8], e_by[128];
  snprintf(e_status, sizeof(e_status), "%s", status && strcmp(status, "1") == 0 ? "1" : "0");
  db_escape(e_by, update_by ? update_by : "");
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char now[32];
  utc_now(now, sizeof(now));
  char sql[512];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_user SET status='%s', update_by='%s', update_time='%s' WHERE user_id = %ld%s",
    e_status, e_by, now, user_id, ta);
  r.ok = exec(sql);
  if (r.ok) r.affected = (long)mysql_affected_rows(db_conn());
  db_unlock();
  return r;
}

char *db_user_auth_role_json(long user_id, long tenant_id) {
  db_lock();
  cJSON *user = build_user_all_info(user_id, tenant_id);
  cJSON *all_roles = build_all_roles(tenant_id);
  db_unlock();

  // 标记用户已拥有的角色 flag
  cJSON *roles = cJSON_CreateArray();
  cJSON *role = NULL;
  cJSON_ArrayForEach(role, all_roles) {
    cJSON *rid = cJSON_GetObjectItem(role, "roleId");
    long role_id = rid ? (long)rid->valuedouble : 0;
    int has = 0;
    if (user) {
      cJSON *ur = cJSON_GetObjectItem(user, "roles");
      cJSON *it = NULL;
      cJSON_ArrayForEach(it, ur) {
        cJSON *id = cJSON_GetObjectItem(it, "roleId");
        if (id && (long)id->valuedouble == role_id) { has = 1; break; }
      }
    }
    cJSON *copy = cJSON_Duplicate(role, 1);
    cJSON_AddBoolToObject(copy, "flag", has);
    cJSON_AddItemToArray(roles, copy);
  }
  cJSON_Delete(all_roles);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "roles", roles);
  if (user) cJSON_AddItemToObject(data, "user", user);
  char *out = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  return out;
}

db_result_t db_user_update_auth_role(long user_id, const long *role_ids, int role_count,
                                     const char *update_by, long tenant_id) {
  db_result_t r = { 0 };
  db_lock();
  if (any_super_role(role_ids, role_count)) {
    snprintf(r.err, sizeof(r.err), "超级管理员角色不允许通过该接口分配");
    db_unlock();
    return r;
  }
  // 角色数量必须与入参一致，含外租户角色则拒绝（对齐 resolveRoles，不静默丢弃）
  if (!roles_all_in_tenant(role_ids, role_count, tenant_id)) {
    snprintf(r.err, sizeof(r.err), "存在不属于当前租户的角色，操作被拒绝");
    db_unlock();
    return r;
  }
  char e_by[128];
  db_escape(e_by, update_by ? update_by : "");
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char now[32];
  utc_now(now, sizeof(now));

  if (!exec("START TRANSACTION")) { db_unlock(); return r; }
  char sql[640];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_user SET update_by='%s', update_time='%s' WHERE user_id = %ld%s", e_by, now, user_id, ta);
  if (!exec(sql)) { exec("ROLLBACK"); db_unlock(); return r; }
  snprintf(sql, sizeof(sql), "DELETE FROM sys_user_role WHERE user_id = %ld", user_id);
  exec(sql);
  if (role_count > 0) {
    int off = snprintf(sql, sizeof(sql), "INSERT INTO sys_user_role (user_id, role_id) VALUES ");
    for (int i = 0; i < role_count; i++)
      off += snprintf(sql + off, sizeof(sql) - off, "%s(%ld,%ld)", i ? "," : "", user_id, role_ids[i]);
    exec(sql);
  }
  exec("COMMIT");
  r.ok = true;
  db_unlock();
  return r;
}

bool db_user_exists_in_tenant(long user_id, long tenant_id) {
  db_lock();
  char ta[64];
  tenant_and(ta, sizeof(ta), NULL, tenant_id);
  char sql[256];
  snprintf(sql, sizeof(sql),
    "SELECT 1 FROM sys_user WHERE user_id = %ld AND del_flag = '0'%s LIMIT 1", user_id, ta);
  MYSQL_RES *res = q(sql);
  bool found = false;
  if (res) { found = mysql_fetch_row(res) != NULL; mysql_free_result(res); }
  db_unlock();
  return found;
}

int db_user_ids_by_roles(const long *role_ids, int role_count, long *out, int max) {
  if (role_count <= 0) return 0;
  db_lock();
  char in_buf[1024];
  in_clause(in_buf, sizeof(in_buf), role_ids, role_count);
  char sql[1280];
  snprintf(sql, sizeof(sql),
    "SELECT DISTINCT user_id FROM sys_user_role WHERE role_id IN %s", in_buf);
  MYSQL_RES *res = q(sql);
  int n = 0;
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && n < max) {
      if (row[0]) out[n++] = atol(row[0]);
    }
    mysql_free_result(res);
  }
  db_unlock();
  return n;
}

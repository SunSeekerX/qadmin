// sys_job + mon_job_log CRUD 查询实现（db_job.h 声明的落地）
// 列名/逻辑逐字对齐 NestJS mon_job.service.ts；与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）
// sys_job 无 del_flag/租户行过滤，硬删除；用户输入一律 db_escape 转义防注入
#include "modules/monitor/db_job.h"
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
    log_error("db_job", "查询失败: %s\nSQL: %s", mysql_error(c), sql);
    return NULL;
  }
  return mysql_store_result(c);
}

// 执行非 SELECT，返回受影响行数；失败返回 -1。调用方持锁
static int exec_sql(const char *sql) {
  MYSQL *c = db_conn();
  if (mysql_query(c, sql) != 0) {
    log_error("db_job", "执行失败: %s\nSQL: %s", mysql_error(c), sql);
    return -1;
  }
  return (int)mysql_affected_rows(c);
}

// UTC now "YYYY-MM-DD HH:MM:SS"（进程恒 UTC，时间显式写入）
static void utc_now(char *out, int size) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tmv);
}

// 程序 id 数组 → "(1,2,3)"；count<=0 写 "(0)"（防空 IN 语法错）
static void id_in(char *buf, int size, const long *ids, int count) {
  int off = snprintf(buf, size, "(");
  if (count <= 0) { snprintf(buf + off, size - off, "0)"); return; }
  for (int i = 0; i < count; i++) off += snprintf(buf + off, size - off, "%s%ld", i ? "," : "", ids[i]);
  snprintf(buf + off, size - off, ")");
}

// 字段拷贝助手（行结构填充）
static void cp(char *dst, int size, const char *src) {
  snprintf(dst, size, "%s", src ? src : "");
}

// ========== cron tick 用：启用任务 / 单任务装载 ==========

int db_job_list_enabled(mon_job_row_t *out, int max) {
  db_lock();
  MYSQL_RES *res = q(
    "SELECT job_id, job_name, job_group, invoke_target, cron_expression, misfire_policy, "
    "concurrent, status, tenant_scope, remark FROM sys_job WHERE status='0' ORDER BY create_time ASC");
  int n = 0;
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL && n < max) {
      mon_job_row_t *r = &out[n++];
      r->job_id = row[0] ? atol(row[0]) : 0;
      cp(r->job_name, sizeof(r->job_name), row[1]);
      cp(r->job_group, sizeof(r->job_group), row[2]);
      cp(r->invoke_target, sizeof(r->invoke_target), row[3]);
      cp(r->cron_expression, sizeof(r->cron_expression), row[4]);
      cp(r->misfire_policy, sizeof(r->misfire_policy), row[5]);
      cp(r->concurrent, sizeof(r->concurrent), row[6]);
      cp(r->status, sizeof(r->status), row[7]);
      cp(r->tenant_scope, sizeof(r->tenant_scope), row[8]);
      cp(r->remark, sizeof(r->remark), row[9]);
    }
    mysql_free_result(res);
  }
  db_unlock();
  return n;
}

bool db_job_one(long job_id, mon_job_row_t *out) {
  char sql[256];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT job_id, job_name, job_group, invoke_target, cron_expression, misfire_policy, "
    "concurrent, status, tenant_scope, remark FROM sys_job WHERE job_id=%ld LIMIT 1", job_id);
  bool found = false;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      out->job_id = row[0] ? atol(row[0]) : 0;
      cp(out->job_name, sizeof(out->job_name), row[1]);
      cp(out->job_group, sizeof(out->job_group), row[2]);
      cp(out->invoke_target, sizeof(out->invoke_target), row[3]);
      cp(out->cron_expression, sizeof(out->cron_expression), row[4]);
      cp(out->misfire_policy, sizeof(out->misfire_policy), row[5]);
      cp(out->concurrent, sizeof(out->concurrent), row[6]);
      cp(out->status, sizeof(out->status), row[7]);
      cp(out->tenant_scope, sizeof(out->tenant_scope), row[8]);
      cp(out->remark, sizeof(out->remark), row[9]);
      found = true;
    }
    mysql_free_result(res);
  }
  db_unlock();
  return found;
}

// ========== 任务列表分页 ==========

char *db_job_list_json(const char *job_name, const char *job_group, const char *status,
                       int page_num, int page_size) {
  char where[1024];
  int wo = 0;

  db_lock();
  wo += snprintf(where + wo, sizeof(where) - wo, "1=1");
  if (job_name && job_name[0]) {
    char *esc = db_escape_dup(job_name);
    if (esc) {
      int _n = snprintf(where + wo, sizeof(where) - wo, " AND job_name LIKE '%%%s%%'", esc);
      if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (job_group && job_group[0]) {
    char *esc = db_escape_dup(job_group);
    if (esc) {
      int _n = snprintf(where + wo, sizeof(where) - wo, " AND job_group='%s'", esc);
      if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (status && status[0]) {
    char *esc = db_escape_dup(status);
    if (esc) {
      int _n = snprintf(where + wo, sizeof(where) - wo, " AND status='%s'", esc);
      if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; }
      free(esc);
    }
  }

  long total = 0;
  char csql[1200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM sys_job WHERE %s", where);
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
    "SELECT job_id, job_name, job_group, invoke_target, cron_expression, misfire_policy, "
    "concurrent, status, tenant_scope, remark, create_by, create_time, update_by, update_time "
    "FROM sys_job WHERE %s ORDER BY create_time ASC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "jobId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "jobName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "jobGroup", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "invokeTarget", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "cronExpression", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "misfirePolicy", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "concurrent", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "status", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "tenantScope", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "remark", row[9] ? row[9] : "");
      cJSON_AddStringToObject(o, "createBy", row[10] ? row[10] : "");
      cJSON_AddStringToObject(o, "createTime", row[11] ? row[11] : "");
      cJSON_AddStringToObject(o, "updateBy", row[12] ? row[12] : "");
      cJSON_AddStringToObject(o, "updateTime", row[13] ? row[13] : "");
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

char *db_job_one_json(long job_id) {
  char sql[512];
  db_lock();
  snprintf(sql, sizeof(sql),
    "SELECT job_id, job_name, job_group, invoke_target, cron_expression, misfire_policy, "
    "concurrent, status, tenant_scope, remark, create_by, create_time, update_by, update_time "
    "FROM sys_job WHERE job_id=%ld LIMIT 1", job_id);
  cJSON *o = NULL;
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row) {
      o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "jobId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "jobName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "jobGroup", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "invokeTarget", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "cronExpression", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "misfirePolicy", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "concurrent", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "status", row[7] ? row[7] : "");
      cJSON_AddStringToObject(o, "tenantScope", row[8] ? row[8] : "");
      cJSON_AddStringToObject(o, "remark", row[9] ? row[9] : "");
      cJSON_AddStringToObject(o, "createBy", row[10] ? row[10] : "");
      cJSON_AddStringToObject(o, "createTime", row[11] ? row[11] : "");
      cJSON_AddStringToObject(o, "updateBy", row[12] ? row[12] : "");
      cJSON_AddStringToObject(o, "updateTime", row[13] ? row[13] : "");
    }
    mysql_free_result(res);
  }
  db_unlock();
  if (!o) return strdup("null");
  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

// ========== 新增 / 编辑 / 改状态 / 删除 ==========

// 单字符枚举归一化：v 命中候选集 set 中任一字符则原样返回该单字符串，否则返回 def。
// 杜绝超长/非法枚举输入打爆定长缓冲（值受控，无需转义）。返回静态/入参指针，调用方不 free
static const char *enum1(const char *v, const char *set, const char *def) {
  if (v && v[0] && v[1] == '\0' && strchr(set, v[0])) return v;
  return def;
}

db_result_t db_job_add(const char *job_name, const char *job_group, const char *invoke_target,
                       const char *cron_expression, const char *misfire_policy, const char *concurrent,
                       const char *status, const char *tenant_scope, const char *remark, const char *cu_by) {
  db_result_t out = { 0 };
  char now[32];
  utc_now(now, sizeof(now));
  char misfire_e[16], conc_e[8];
  char status_e[8], scope_e[8];
  db_lock();
  char *name_e = db_escape_dup(job_name ? job_name : "");
  char *group_e = db_escape_dup((job_group && job_group[0]) ? job_group : "DEFAULT");
  char *target_e = db_escape_dup(invoke_target ? invoke_target : "");
  char *cron_e = db_escape_dup(cron_expression ? cron_expression : "");
  char *remark_e = db_escape_dup(remark ? remark : "");
  char *by_e = db_escape_dup(cu_by ? cu_by : "");
  if (!name_e || !group_e || !target_e || !cron_e || !remark_e || !by_e) {
    free(name_e); free(group_e); free(target_e); free(cron_e); free(remark_e); free(by_e);
    snprintf(out.err, sizeof(out.err), "内存不足");
    db_unlock();
    return out;
  }
  // 枚举字段归一化到受控单字符后写入缓冲（杜绝超长输入打爆定长栈缓冲；值受控无需 db_escape）
  snprintf(misfire_e, sizeof(misfire_e), "%s", enum1(misfire_policy, "123", "3"));
  snprintf(conc_e, sizeof(conc_e), "%s", enum1(concurrent, "01", "1"));
  snprintf(status_e, sizeof(status_e), "%s", enum1(status, "01", "0"));
  snprintf(scope_e, sizeof(scope_e), "%s", enum1(tenant_scope, "01", "0"));
  char sql[2048];
  snprintf(sql, sizeof(sql),
    "INSERT INTO sys_job (job_name, job_group, invoke_target, cron_expression, misfire_policy, "
    "concurrent, status, tenant_scope, remark, create_by, update_by, create_time, update_time) "
    "VALUES ('%s','%s','%s','%s','%s','%s','%s','%s','%s','%s','%s','%s','%s')",
    name_e, group_e, target_e, cron_e, misfire_e, conc_e, status_e, scope_e, remark_e, by_e, by_e, now, now);
  free(name_e); free(group_e); free(target_e); free(cron_e); free(remark_e); free(by_e);
  if (exec_sql(sql) < 0) {
    snprintf(out.err, sizeof(out.err), "新增失败");
    db_unlock();
    return out;
  }
  out.affected = (long)mysql_insert_id(db_conn());
  db_unlock();
  out.ok = true;
  return out;
}

db_result_t db_job_update(long job_id, const char *job_name, const char *job_group, const char *invoke_target,
                          const char *cron_expression, const char *misfire_policy, const char *concurrent,
                          const char *status, const char *tenant_scope, const char *remark, const char *update_by) {
  db_result_t out = { 0 };
  char now[32];
  utc_now(now, sizeof(now));
  char misfire_e[16], conc_e[8];
  char status_e[8], scope_e[8];
  db_lock();
  char *name_e = db_escape_dup(job_name ? job_name : "");
  char *group_e = db_escape_dup((job_group && job_group[0]) ? job_group : "DEFAULT");
  char *target_e = db_escape_dup(invoke_target ? invoke_target : "");
  char *cron_e = db_escape_dup(cron_expression ? cron_expression : "");
  char *remark_e = db_escape_dup(remark ? remark : "");
  char *by_e = db_escape_dup(update_by ? update_by : "");
  if (!name_e || !group_e || !target_e || !cron_e || !remark_e || !by_e) {
    free(name_e); free(group_e); free(target_e); free(cron_e); free(remark_e); free(by_e);
    snprintf(out.err, sizeof(out.err), "内存不足");
    db_unlock();
    return out;
  }
  // 枚举字段归一化到受控单字符后写入缓冲（杜绝超长输入打爆定长栈缓冲；值受控无需 db_escape）
  snprintf(misfire_e, sizeof(misfire_e), "%s", enum1(misfire_policy, "123", "3"));
  snprintf(conc_e, sizeof(conc_e), "%s", enum1(concurrent, "01", "1"));
  snprintf(status_e, sizeof(status_e), "%s", enum1(status, "01", "0"));
  snprintf(scope_e, sizeof(scope_e), "%s", enum1(tenant_scope, "01", "0"));
  char sql[2048];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_job SET job_name='%s', job_group='%s', invoke_target='%s', cron_expression='%s', "
    "misfire_policy='%s', concurrent='%s', status='%s', tenant_scope='%s', remark='%s', "
    "update_by='%s', update_time='%s' WHERE job_id=%ld",
    name_e, group_e, target_e, cron_e, misfire_e, conc_e, status_e, scope_e, remark_e, by_e, now, job_id);
  free(name_e); free(group_e); free(target_e); free(cron_e); free(remark_e); free(by_e);
  if (exec_sql(sql) < 0) {
    snprintf(out.err, sizeof(out.err), "更新失败");
    db_unlock();
    return out;
  }
  db_unlock();
  out.ok = true;
  out.affected = job_id;
  return out;
}

db_result_t db_job_change_status(long job_id, const char *status, const char *update_by) {
  db_result_t out = { 0 };
  char now[32];
  utc_now(now, sizeof(now));
  char status_e[8];
  db_lock();
  snprintf(status_e, sizeof(status_e), "%s", enum1(status, "01", "0"));
  char *by_e = db_escape_dup(update_by ? update_by : "");
  if (!by_e) {
    snprintf(out.err, sizeof(out.err), "内存不足");
    db_unlock();
    return out;
  }
  char sql[256];
  snprintf(sql, sizeof(sql),
    "UPDATE sys_job SET status='%s', update_by='%s', update_time='%s' WHERE job_id=%ld",
    status_e, by_e, now, job_id);
  free(by_e);
  if (exec_sql(sql) < 0) {
    snprintf(out.err, sizeof(out.err), "更新失败");
    db_unlock();
    return out;
  }
  db_unlock();
  out.ok = true;
  out.affected = job_id;
  return out;
}

db_result_t db_job_delete(const long *job_ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  id_in(in, sizeof(in), job_ids, count);
  char sql[4300];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM sys_job WHERE job_id IN %s", in);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

// ========== 调度日志 ==========

db_result_t db_job_add_log(const char *job_name, const char *job_group, const char *invoke_target,
                           const char *job_message, const char *status, const char *exception_info) {
  db_result_t out = { 0 };
  char now[32];
  utc_now(now, sizeof(now));
  char status_e[8];
  db_lock();
  char *name_e = db_escape_dup(job_name ? job_name : "");
  char *group_e = db_escape_dup(job_group ? job_group : "");
  char *target_e = db_escape_dup(invoke_target ? invoke_target : "");
  char *msg_e = db_escape_dup(job_message ? job_message : "");
  snprintf(status_e, sizeof(status_e), "%s", enum1(status, "01", "0"));
  if (!name_e || !group_e || !target_e || !msg_e) {
    free(name_e); free(group_e); free(target_e); free(msg_e);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }

  // exception_info 可能较大，单独转义到堆缓冲（2*len+1）
  const char *ex_in = exception_info ? exception_info : "";
  size_t exlen = strlen(ex_in);
  char *ex_e = malloc(exlen * 2 + 1);
  if (!ex_e) {
    free(name_e); free(group_e); free(target_e); free(msg_e);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }
  db_escape(ex_e, ex_in);

  size_t sqlsize = exlen * 2 + 2048;
  char *sql = malloc(sqlsize);
  if (!sql) {
    free(name_e); free(group_e); free(target_e); free(msg_e); free(ex_e);
    snprintf(out.err, sizeof(out.err), "内存不足"); db_unlock(); return out;
  }
  snprintf(sql, sqlsize,
    "INSERT INTO mon_job_log (job_name, job_group, invoke_target, job_message, status, exception_info, create_time) "
    "VALUES ('%s','%s','%s','%s','%s','%s','%s')",
    name_e, group_e, target_e, msg_e, status_e, ex_e, now);
  if (exec_sql(sql) < 0) {
    snprintf(out.err, sizeof(out.err), "写日志失败");
    free(name_e); free(group_e); free(target_e); free(msg_e); free(ex_e); free(sql); db_unlock();
    return out;
  }
  out.affected = (long)mysql_insert_id(db_conn());
  free(name_e); free(group_e); free(target_e); free(msg_e); free(ex_e); free(sql);
  db_unlock();
  out.ok = true;
  return out;
}

char *db_job_log_list_json(const char *job_name, const char *job_group, const char *status,
                           const char *begin, const char *end, int page_num, int page_size) {
  char where[1024];
  int wo = 0;

  db_lock();
  wo += snprintf(where + wo, sizeof(where) - wo, "1=1");
  if (job_name && job_name[0]) {
    char *esc = db_escape_dup(job_name);
    if (esc) {
      int _n = snprintf(where + wo, sizeof(where) - wo, " AND job_name LIKE '%%%s%%'", esc);
      if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (job_group && job_group[0]) {
    char *esc = db_escape_dup(job_group);
    if (esc) {
      int _n = snprintf(where + wo, sizeof(where) - wo, " AND job_group='%s'", esc);
      if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (status && status[0]) {
    char *esc = db_escape_dup(status);
    if (esc) {
      int _n = snprintf(where + wo, sizeof(where) - wo, " AND status='%s'", esc);
      if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (begin && begin[0]) {
    char *esc = db_escape_dup(begin);
    if (esc) {
      int _n = snprintf(where + wo, sizeof(where) - wo, " AND create_time >= '%s'", esc);
      if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; }
      free(esc);
    }
  }
  if (end && end[0]) {
    char *esc = db_escape_dup(end);
    if (esc) {
      int _n = snprintf(where + wo, sizeof(where) - wo, " AND create_time <= '%s'", esc);
      if (_n > 0) { wo += _n; if (wo >= (int)sizeof(where)) wo = (int)sizeof(where) - 1; }
      free(esc);
    }
  }

  long total = 0;
  char csql[1200];
  snprintf(csql, sizeof(csql), "SELECT COUNT(*) FROM mon_job_log WHERE %s", where);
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
    "SELECT job_log_id, job_name, job_group, invoke_target, job_message, status, exception_info, create_time "
    "FROM mon_job_log WHERE %s ORDER BY create_time ASC LIMIT %d, %d", where, skip, ps);
  cJSON *rows = cJSON_CreateArray();
  MYSQL_RES *res = q(sql);
  if (res) {
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != NULL) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "jobLogId", row[0] ? (double)atol(row[0]) : 0);
      cJSON_AddStringToObject(o, "jobName", row[1] ? row[1] : "");
      cJSON_AddStringToObject(o, "jobGroup", row[2] ? row[2] : "");
      cJSON_AddStringToObject(o, "invokeTarget", row[3] ? row[3] : "");
      cJSON_AddStringToObject(o, "jobMessage", row[4] ? row[4] : "");
      cJSON_AddStringToObject(o, "status", row[5] ? row[5] : "");
      cJSON_AddStringToObject(o, "exceptionInfo", row[6] ? row[6] : "");
      cJSON_AddStringToObject(o, "createTime", row[7] ? row[7] : "");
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

db_result_t db_job_log_delete(const long *job_log_ids, int count) {
  db_result_t out = { 0 };
  if (count <= 0) { out.ok = true; return out; }
  char in[4096];
  id_in(in, sizeof(in), job_log_ids, count);
  char sql[4300];
  db_lock();
  snprintf(sql, sizeof(sql), "DELETE FROM mon_job_log WHERE job_log_id IN %s", in);
  int aff = exec_sql(sql);
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "删除失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

db_result_t db_job_log_clean(void) {
  db_result_t out = { 0 };
  db_lock();
  int aff = exec_sql("DELETE FROM mon_job_log");
  db_unlock();
  if (aff < 0) { snprintf(out.err, sizeof(out.err), "清空失败"); return out; }
  out.ok = true;
  out.affected = aff;
  return out;
}

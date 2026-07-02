// sys_job 定时任务 + mon_job_log 调度日志 CRUD（db_job.c 落地）
// 列名/逻辑逐字对齐 NestJS mon_job.service.ts；与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）
// sys_job 无 del_flag，硬删除；无租户列过滤（tenant_scope 是执行范围标记，不是行过滤列）
// 用户输入一律 db_escape 转义防注入；程序数据（id 数组等）直接拼
#ifndef QADMIN_DB_JOB_H
#define QADMIN_DB_JOB_H

#include "common/db_rbac.h"  // db_result_t

// 调度线程用的任务行（内存结构，避免 tick 解析 JSON）
typedef struct {
  long job_id;
  char job_name[128];
  char job_group[128];
  char invoke_target[256];
  char cron_expression[256];
  char misfire_policy[8];
  char concurrent[4];
  char status[4];
  char tenant_scope[4];
  char remark[256];
} mon_job_row_t;

// 取启用任务（status='0'）写入 out（最多 max），返回数量。供 cron tick 遍历
int db_job_list_enabled(mon_job_row_t *out, int max);

// 单任务（按 id 装入 row），找到返回 true。供手动执行/编辑校验
bool db_job_one(long job_id, mon_job_row_t *out);

// 列表分页（filters jobName(Like)/jobGroup(=)/status(=)，order create_time ASC）。返回 {rows,total} JSON；调用方 free
char *db_job_list_json(const char *job_name, const char *job_group, const char *status,
                       int page_num, int page_size);

// 单任务 JSON（findById，null 则 "null"）；调用方 free
char *db_job_one_json(long job_id);

// 新增任务（落 create_by/update_by=cu_by、create_time/update_time=now）
db_result_t db_job_add(const char *job_name, const char *job_group, const char *invoke_target,
                       const char *cron_expression, const char *misfire_policy, const char *concurrent,
                       const char *status, const char *tenant_scope, const char *remark, const char *cu_by);

// 编辑任务（按 job_id 更新字段 + update_by/update_time）
db_result_t db_job_update(long job_id, const char *job_name, const char *job_group, const char *invoke_target,
                          const char *cron_expression, const char *misfire_policy, const char *concurrent,
                          const char *status, const char *tenant_scope, const char *remark, const char *update_by);

// 改状态（仅持久化，下一次 tick 自动按新状态调度）
db_result_t db_job_change_status(long job_id, const char *status, const char *update_by);

// 删除任务（硬删，IN 一条 SQL）
db_result_t db_job_delete(const long *job_ids, int count);

// ===== 调度日志 mon_job_log =====

// 写一条调度日志（cron tick / 手动执行后调用）。create_time=now
db_result_t db_job_add_log(const char *job_name, const char *job_group, const char *invoke_target,
                           const char *job_message, const char *status, const char *exception_info);

// 调度日志分页（filters jobName(Like)/jobGroup(=)/status(=) + create_time 范围）。begin/end 为业务时区字符串直传
char *db_job_log_list_json(const char *job_name, const char *job_group, const char *status,
                           const char *begin, const char *end, int page_num, int page_size);

// 删除调度日志（IN 一条 SQL）
db_result_t db_job_log_delete(const long *job_log_ids, int count);

// 清空调度日志
db_result_t db_job_log_clean(void);

#endif

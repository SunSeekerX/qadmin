// API 访问/错误日志 DB 层声明（db_apilog.c 落地）
// 逐字对齐 NestJS infra/api_log.service.ts：访问日志 api_access_log + 错误日志 api_error_log
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 日志表无租户隔离、无 del_flag（硬删除）
#ifndef QADMIN_DB_APILOG_H
#define QADMIN_DB_APILOG_H

#include "common/db_rbac.h"  // db_result_t

// ===== 写入（热路径，调用方 fire-and-forget，失败仅打印不阻塞）=====

// 写访问日志一行（所有字段已在调用方截断/脱敏）。create_time 由本函数取 UTC now
void db_apilog_add_access(long user_id, const char *method, const char *url, const char *params,
                          const char *ip, const char *ua, int status, int result_code,
                          const char *result_msg, long duration);

// 写错误日志一行（仅 HTTP>=500 时调用）。create_time 由本函数取 UTC now
void db_apilog_add_error(long user_id, const char *method, const char *url, const char *params,
                         const char *ip, const char *ua, const char *exc_name,
                         const char *exc_message, const char *exc_stack);

// ===== 查询 =====

// 访问日志分页：request_url(Like)/user_id(=,truthy)/create_time(>=begin <=end) 过滤，id DESC
// begin_utc/end_utc 为已转 UTC 的时间串（可空）。返回 { rows, total } data JSON，调用方 free
char *db_apilog_access_list_json(const char *request_url, long user_id, const char *begin_utc,
                                 const char *end_utc, int page_num, int page_size);

// 错误日志分页：request_url(Like)/process_status(=) 过滤，id DESC。返回 { rows, total }，调用方 free
char *db_apilog_error_list_json(const char *request_url, const char *process_status,
                                int page_num, int page_size);

// 更新错误日志处理状态（1已处理 2已忽略）。日志不存在 ok=false 填 err
db_result_t db_apilog_update_error_process(long id, const char *process_status);

// 清空访问日志（DELETE 全表）
void db_apilog_clean_access(void);

// 删除 cutoff_utc 之前的日志，分批 LIMIT 1000，返回删除条数。table 为内部常量表名
long db_apilog_clean_before(const char *table, const char *cutoff_utc);

#endif

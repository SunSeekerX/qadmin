// 监控审计日志查询：操作日志 mon_oper_log / 登录日志 mon_logininfor
// 逐字对齐 NestJS mon_log.service.ts（operLogList/logininforList/delete/clean）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// 这两张表为审计日志表，无租户列、无 del_flag，硬删除
#ifndef QADMIN_DB_MONLOG_H
#define QADMIN_DB_MONLOG_H

#include "common/db_rbac.h"  // db_result_t

#include <stdbool.h>

// ===== 操作日志 mon_oper_log =====

// 写一行操作审计日志（@Log 拦截器等价：业务写端点成功/失败后调用）。
// 所有字符串入参可空（按空串处理），内部转义防注入；oper_time 用 UTC now。失败仅打印不阻断业务
void db_oper_log_insert(const char *title, const char *business_type, const char *method,
                        const char *request_method, const char *oper_name, const char *dept_name,
                        const char *oper_url, const char *oper_ip, const char *oper_param,
                        int status, const char *error_msg);

// 分页查询（返回 {rows,total} JSON 串，调用方 free）。
// begin/end 为前端业务时区字符串（直传 oper_time 比较，见 knownGaps）；
// order_by_column 为前端排序列名（白名单校验），is_asc=="descending" → DESC
char *db_operlog_list_json(const char *title, const char *oper_name, const char *business_type,
                           const char *status, const char *begin, const char *end,
                           const char *order_by_column, const char *is_asc, int page_num, int page_size);

// 按 id 列表硬删除（IN 一条 SQL）
db_result_t db_operlog_delete(const long *oper_ids, int count);

// 清空全表
db_result_t db_operlog_clean(void);

// ===== 登录日志 mon_logininfor =====

// 写一行登录日志（对齐 NestJS addLogininfor 的 MySQL 落库部分）。success=true → status='0' 否则 '1'。
// 所有字符串入参可空；login_time 用 UTC now。失败仅打印不阻断登录。
// online 会话键写入由 login.c 负责（需 Redis + 完整会话上下文）
void db_logininfor_insert(const char *user_name, const char *ipaddr, const char *login_location,
                          const char *browser, const char *os, const char *msg, bool success);

char *db_logininfor_list_json(const char *ipaddr, const char *user_name, const char *status,
                              const char *begin, const char *end,
                              const char *order_by_column, const char *is_asc, int page_num, int page_size);

db_result_t db_logininfor_delete(const long *info_ids, int count);

db_result_t db_logininfor_clean(void);

#endif

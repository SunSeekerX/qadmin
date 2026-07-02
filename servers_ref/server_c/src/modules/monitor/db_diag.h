// 诊断 Key 持久化（sys_config 的 mon_diag_api_key 行）
// 逐字对齐 NestJS MonDiagnosticsService.DIAG_KEY_CONFIG / Go diagKeyConfig = "mon_diag_api_key"
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；config_key 是程序常量，无需转义
#ifndef QADMIN_DB_DIAG_H
#define QADMIN_DB_DIAG_H

#include <stdbool.h>

// 取诊断 Key（mon_diag_api_key 的 config_value）。写入 out；不存在写空串。返回 out
char *db_diag_get_key(char *out, int out_size);

// upsert 诊断 Key：存在则更新 config_value，否则插入一行（含 configName/remark/createBy）。
// 成功返回 true。cu_by 为操作人（create_by/update_by）
bool db_diag_set_key(const char *key, const char *cu_by);

#endif

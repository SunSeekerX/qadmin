// monitor dashboard / resource 只读查询 + 表大小快照采集（db_monitor.c 落地）
// 与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）；逐字对齐 NestJS mon_dashboard.service.ts +
// mon_resource_monitor.service.ts + server_go monitor_service.go
// 全部只读 / 程序数据拼接；外部入参（tableName）一律 db_escape 转义防注入
#ifndef QADMIN_DB_MONITOR_H
#define QADMIN_DB_MONITOR_H

#include "common/db_rbac.h"  // db_result_t

// MySQL 服务端状态 JSON（version/uptime/connections/.../tableCount）；调用方 free
char *db_monitor_mysql_status_json(void);

// 表大小快照采集：SHOW TABLE STATUS → 批量 INSERT sys_table_size_snapshot + 清理 30 天前
// 对齐 NestJS _collectTableSizes / Go CollectTableSizes（cron 调用）
db_result_t db_monitor_collect_table_sizes(void);

// 最新一批表大小快照（MAX(snapshot_at) 那批，按 data_size_mb DESC）JSON 数组；调用方 free
char *db_monitor_latest_table_sizes_json(void);

// 指定表的趋势（snapshot_at > now-days）JSON 数组；tableName 外部入参须转义；调用方 free
char *db_monitor_table_size_trend_json(const char *table_name, int days);

#endif

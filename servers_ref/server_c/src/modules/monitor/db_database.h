// 数据库浏览（监控）：INFORMATION_SCHEMA 只读自省，逐字对齐 NestJS mon_database.service.ts
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）
// 防注入：表/列名先过标识符白名单(^[A-Za-z0-9_]+$)，再 information_schema 存在性校验，
//   仅用「确认存在的真实标识符」拼反引号 SQL；过滤/排序值一律 db_escape 转义
// 全库读（含凭据表），端点须锁 admin 角色（modules/monitor/database.c 内 dbmon_require_admin）
#ifndef QADMIN_DB_DATABASE_H
#define QADMIN_DB_DATABASE_H

// 所有 list/详情查询返回 malloc 的 JSON 串，调用方 free；
// 表不存在 / 列不存在 / 查询失败 → 返回 NULL（handler 据此回 500「表不存在」）

// 全部表元信息（data JSON 数组）
char *db_dbmon_tables_json(void);

// 表列信息（校验表存在；data JSON 数组）
char *db_dbmon_columns_json(const char *table_name);

// 表索引 SHOW INDEX（校验表存在；data JSON 数组，列动态读取）
char *db_dbmon_indexes_json(const char *table_name);

// 表数据分页 + 过滤 + 排序（校验表/列存在；返回 { rows, total, columns }）
// filter_mode=="exact" 精确匹配，否则 LIKE %v%；is_asc=="ascending" → ASC 否则 DESC
char *db_dbmon_table_data_json(const char *table_name,
                               const char *filter_column, const char *filter_value, const char *filter_mode,
                               const char *order_by_column, const char *is_asc,
                               int page_num, int page_size);

// 建表语句（校验表存在；返回 { tableName, createSql }）
char *db_dbmon_create_sql_json(const char *table_name);

#endif

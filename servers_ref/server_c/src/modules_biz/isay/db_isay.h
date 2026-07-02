// 随言 biz_isay CRUD 查询声明（db_isay.c 落地）。逐字对齐 NestJS IsayService
// biz_isay 为全局表，无租户隔离；硬删除（无 del_flag）；与 db.c 共用同一 MySQL 连接 + 锁
// 用户输入一律 db_escape 转义
#ifndef QADMIN_DB_ISAY_H
#define QADMIN_DB_ISAY_H

#include <stdbool.h>
#include "common/db_rbac.h"  // db_result_t

// 列表分页（管理端，全字段）：status(=) + keyword(content Like)；order create_time DESC
// 返回 { rows, total } data JSON；调用方 free
char *db_isay_list_json(const char *status, const char *keyword, int page_num, int page_size);

// 公开列表（仅 status='0'，select id/content/create_time）：keyword(content Like)；order create_time DESC
// 返回 { rows, total } data JSON；调用方 free
char *db_isay_public_list_json(const char *keyword, int page_num, int page_size);

// 单条（findById），返回 data JSON（不存在返回 "null"）；调用方 free
char *db_isay_one_json(long id);

// 新增（status 缺省 '0'，落 create_by/update_by）
db_result_t db_isay_add(const char *content, const char *status, const char *cu_by);

// 编辑（更新 content/status/update_by/update_time）
db_result_t db_isay_update(long id, const char *content, const char *status, const char *by);

// 删除（硬删，IN(...) 一条 SQL）
db_result_t db_isay_delete(const long *ids, int count);

#endif

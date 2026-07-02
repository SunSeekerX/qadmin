// sys_notice 公告 CRUD 查询声明（db_notice.c 落地）
// 列名/逻辑逐字对齐 NestJS sys_notice.service.ts；与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）
// 硬删除（sys_notice 无 del_flag）；用户输入一律 db_escape 转义；tenant_id<0 不过滤
#ifndef QADMIN_DB_NOTICE_H
#define QADMIN_DB_NOTICE_H

#include <stdbool.h>
#include "common/db_rbac.h"  // db_result_t

// 公告列表分页：noticeTitle/createBy(Like) + noticeType(=)；租户过滤。返回 { rows, total } data JSON；调用方 free
char *db_notice_list_json(const char *notice_title, const char *create_by, const char *notice_type,
                          long tenant_id, int page_num, int page_size);

// 单公告（findById），返回 data JSON（不存在返回 "null"）；调用方 free
char *db_notice_one_json(long notice_id, long tenant_id);

// 新增/编辑公告：notice_id<=0 新增（落 create_by/update_by），否则编辑（校验存在 + 沿用租户号）
db_result_t db_notice_add_or_update(long notice_id, const char *notice_title, const char *notice_type,
                                    const char *notice_content, const char *status, const char *remark,
                                    const char *cu_by, long tenant_id);

// 删除公告（硬删，IN(...) 一条 SQL）；租户过滤
db_result_t db_notice_delete(const long *notice_ids, int count, long tenant_id);

#endif

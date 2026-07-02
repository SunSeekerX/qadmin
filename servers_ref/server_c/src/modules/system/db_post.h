// sys_post 岗位 CRUD 查询声明（db_post.c 落地）
// 列名/逻辑逐字对齐 NestJS sys_post.service.ts；与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）
// 硬删除（sys_post 无 del_flag）；用户输入一律 db_escape 转义；tenant_id<0 不过滤
#ifndef QADMIN_DB_POST_H
#define QADMIN_DB_POST_H

#include <stdbool.h>
#include "common/db_rbac.h"  // db_result_t

// 岗位列表分页：postCode/postName(Like) + status(=)；租户过滤。返回 { rows, total } data JSON；调用方 free
char *db_post_list_json(const char *post_code, const char *post_name, const char *status,
                        long tenant_id, int page_num, int page_size);

// 单岗位（findById），返回 data JSON（不存在返回 "null"）；调用方 free
char *db_post_one_json(long post_id, long tenant_id);

// 岗位编码是否已存在（findByPostCode，租户过滤）。存在返回 true
bool db_post_code_exists(const char *post_code, long tenant_id);

// 新增/编辑岗位：post_id<=0 新增（落 create_by/update_by），否则编辑（校验存在 + 沿用租户号）
db_result_t db_post_add_or_update(long post_id, const char *post_code, const char *post_name,
                                  long post_sort, const char *status, const char *remark,
                                  const char *cu_by, long tenant_id);

// 删除岗位（硬删，IN(...) 一条 SQL）；租户过滤
db_result_t db_post_delete(const long *post_ids, int count, long tenant_id);

#endif

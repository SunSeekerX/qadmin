// sensitive_word 敏感词 CRUD + 启用词查询声明（db_sword.c 落地）
// 列名/逻辑逐字对齐 NestJS sys_sensitive_word.service.ts；与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）
// 硬删除（sensitive_word 无 del_flag）；全局共享表无 tenant_id（不做租户过滤）；用户输入一律 db_escape 转义
#ifndef QADMIN_DB_SWORD_H
#define QADMIN_DB_SWORD_H

#include <stdbool.h>
#include "common/db_rbac.h"  // db_result_t

// 列表分页：word(Like) + status(=)；ORDER BY create_time ASC。返回 { rows, total } data JSON；调用方 free
char *db_sword_list_json(const char *word, const char *status, int page_num, int page_size);

// 单条（findById），返回 data JSON（不存在返回 "null"）；调用方 free
char *db_sword_one_json(long id);

// 新增：create_by/update_by 留默认 ''，create_time=update_time=UTC now。affected 回新增主键
db_result_t db_sword_add(const char *word, const char *status, const char *remark);

// 编辑：存在性校验后仅更新 word/status/update_time（remark/create_* 保留）。不存在 err="敏感词不存在"
db_result_t db_sword_update(long id, const char *word, const char *status);

// 删除（硬删，IN(...) 一条 SQL）
db_result_t db_sword_delete(const long *ids, int count);

// 取启用词（status='0'）的 word 列表，供构建检测 trie。返回 strdup 数组，*out_count 写回数量；
// 调用方逐个 free + free 数组。失败返回 NULL（*out_count=0）
char **db_sword_enabled_words(int *out_count);

#endif

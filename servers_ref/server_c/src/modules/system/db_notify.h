// 站内信 notify_template / notify_message CRUD 查询声明（db_notify.c 落地）
// 列名/逻辑逐字对齐 NestJS sys_notify.service.ts；与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）
// 硬删除（无 del_flag）；用户输入一律 db_escape 转义；这两表无 tenant_id 列，不做租户过滤
#ifndef QADMIN_DB_NOTIFY_H
#define QADMIN_DB_NOTIFY_H

#include <stdbool.h>
#include "common/db_rbac.h"  // db_result_t

// ========== 模板 ==========

// 模板列表分页：name/code(Like) + status(=)，order by create_time。返回 { rows, total } data JSON；调用方 free
char *db_notify_template_list_json(const char *name, const char *code, const char *status,
                                   int page_num, int page_size);

// 单模板（findById），返回 data JSON（不存在返回 "null"）；调用方 free
char *db_notify_template_one_json(long id);

// 新增模板（校验 code 唯一）。落 create_by/update_by + 时间
db_result_t db_notify_template_add(const char *name, const char *code, const char *nickname,
                                   const char *content, const char *type, const char *status,
                                   const char *cu_by);

// 编辑模板（校验存在）
db_result_t db_notify_template_update(long id, const char *name, const char *code, const char *nickname,
                                      const char *content, const char *type, const char *status,
                                      const char *update_by);

// 删除模板（硬删，IN(...) 一条 SQL）
db_result_t db_notify_template_delete(const long *ids, int count);

// ========== 发送 ==========

// 按模板编码向单用户发站内信（status='0' 模板）。模板缺失/停用时 err 填错误信息
// 渲染 {key} → params（cJSON 对象，可空），缺失保留占位
db_result_t db_notify_send(const char *code, long user_id, const char *params_json);

// ========== 我的消息 ==========

// 我的消息分页：userId 过滤 + readStatus(=)，order by id DESC。返回 { rows, total } data JSON；调用方 free
char *db_notify_my_list_json(long user_id, const char *read_status, int page_num, int page_size);

// 未读数量（readStatus='0'）
long db_notify_unread_count(long user_id);

// 标记已读（仅本人未读消息），ids IN(...)
db_result_t db_notify_mark_read(long user_id, const long *ids, int count);

// 全部已读（本人未读消息）
db_result_t db_notify_mark_all_read(long user_id);

// 删除本人消息，ids IN(...)
db_result_t db_notify_delete_message(long user_id, const long *ids, int count);

#endif

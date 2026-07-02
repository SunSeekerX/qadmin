// sms 模块 CRUD 查询声明（db_sms.c 落地）
// 列名/逻辑逐字对齐 NestJS sys_sms.service.ts；与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）
// 表 sms_channel/sms_template/sms_log 无 tenant_id、无 del_flag → 硬删除、无租户过滤
// 敏感字段 api_key/api_secret 仅输出脱敏（对齐 @Sensitive），落库明文；
// 编辑渠道时为脱敏占位/空 → 保留原值不覆盖（对齐 isMaskedOrEmpty）
#ifndef QADMIN_DB_SMS_H
#define QADMIN_DB_SMS_H

#include <stdbool.h>
#include "common/db_rbac.h"  // db_result_t

// ========== 渠道 ==========

// 渠道列表分页：signature(Like) + status(=)。apiKey/apiSecret 输出脱敏。返回 { rows, total } data JSON；调用方 free
char *db_sms_channel_list_json(const char *signature, const char *status, int page_num, int page_size);

// 启用渠道下拉（status='0'，仅 id/signature/code）。返回 JSON 数组串；调用方 free
char *db_sms_channel_enabled_list_json(void);

// 单渠道（findById），apiKey/apiSecret 输出脱敏。不存在返回 "null"；调用方 free
char *db_sms_channel_one_json(long id);

// 新增/编辑渠道：id<=0 新增，否则编辑（校验存在）。
// keep_key/keep_secret=true 表示该密钥为脱敏占位/空 → 保留原值（对应参数被忽略）
db_result_t db_sms_channel_add_or_update(long id, const char *signature, const char *code, const char *api_url,
                                         const char *api_key, bool keep_key, const char *api_secret, bool keep_secret,
                                         const char *status, const char *remark, const char *cu_by);

// 删除渠道（硬删，IN(...) 一条 SQL）
db_result_t db_sms_channel_delete(const long *ids, int count);

// ========== 模板 ==========

// 模板列表分页：code(Like) + status(=)。返回 { rows, total } data JSON；调用方 free
char *db_sms_template_list_json(const char *code, const char *status, int page_num, int page_size);

// 单模板（findById）。不存在返回 "null"；调用方 free
char *db_sms_template_one_json(long id);

// 模板编码是否已存在（findByCode，编辑排除自身 exclude_id）。存在返回 true
bool db_sms_template_code_exists(const char *code, long exclude_id);

// 新增/编辑模板：id<=0 新增，否则编辑（校验存在）
db_result_t db_sms_template_add_or_update(long id, const char *code, const char *name, const char *content,
                                          const char *api_template_id, long channel_id, const char *status,
                                          const char *remark, const char *cu_by);

// 删除模板（硬删，IN(...) 一条 SQL）
db_result_t db_sms_template_delete(const long *ids, int count);

// ========== 日志 / 发送 ==========

// 日志列表分页：mobile(Like) + sendStatus(=)，order by id DESC。返回 { rows, total } data JSON；调用方 free
char *db_sms_log_list_json(const char *mobile, const char *send_status, int page_num, int page_size);

// send 流程用：按 code 取启用模板（status='0'）；found 写回
typedef struct {
  long id;
  long channel_id;
  char api_template_id[64];
  char *content;  // malloc，调用方 free
  bool found;
} sms_template_row_t;
sms_template_row_t db_sms_template_by_code(const char *code);

// send 流程用：按 id 取启用渠道（status='0'）；found 写回（api_key/api_secret 明文，发送器用）
typedef struct {
  long id;
  char signature[64];
  char code[32];
  char api_url[256];
  char api_key[128];
  char api_secret[256];
  bool found;
} sms_channel_row_t;
sms_channel_row_t db_sms_channel_by_id(long id);

// 落一条发送日志。params 为参数 JSON 串（可空）。返回新增 id（失败 <0）
long db_sms_log_insert(long channel_id, long template_id, const char *template_code, const char *mobile,
                       const char *content, const char *params, const char *send_status, const char *error_msg);

#endif

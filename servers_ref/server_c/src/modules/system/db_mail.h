// mail 模块 CRUD 查询声明（db_mail.c 落地）
// 列名/逻辑逐字对齐 NestJS sys_mail.service.ts；与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）
// 表 mail_account/mail_template/mail_log 无 tenant_id、无 del_flag → 硬删除、无租户过滤
// 敏感字段 password 仅做输出脱敏（与 NestJS @Sensitive 对齐，落库明文），不加密；
// 编辑账号时密码为脱敏占位/空 → 保留原值不覆盖（对齐 isMaskedOrEmpty）
#ifndef QADMIN_DB_MAIL_H
#define QADMIN_DB_MAIL_H

#include <stdbool.h>
#include "common/db_rbac.h"  // db_result_t

// ========== 账号 ==========

// 账号列表分页：mail(Like) + status(=)。password 输出脱敏。返回 { rows, total } data JSON；调用方 free
char *db_mail_account_list_json(const char *mail, const char *status, int page_num, int page_size);

// 启用账号下拉（status='0'，仅 id/name/mail）。返回 JSON 数组串；调用方 free
char *db_mail_account_enabled_list_json(void);

// 单账号（findById），password 输出脱敏。不存在返回 "null"；调用方 free
char *db_mail_account_one_json(long id);

// 新增/编辑账号：id<=0 新增（落 create_by/update_by），否则编辑（校验存在）。
// keep_password=true 表示编辑时密码为脱敏占位/空 → 保留原值（password 参数被忽略）
db_result_t db_mail_account_add_or_update(long id, const char *name, const char *mail, const char *username,
                                          const char *password, bool keep_password, const char *host, long port,
                                          const char *ssl, const char *status, const char *remark, const char *cu_by);

// 删除账号（硬删，IN(...) 一条 SQL）
db_result_t db_mail_account_delete(const long *ids, int count);

// ========== 模板 ==========

// 模板列表分页：code(Like) + status(=)。返回 { rows, total } data JSON；调用方 free
char *db_mail_template_list_json(const char *code, const char *status, int page_num, int page_size);

// 单模板（findById）。不存在返回 "null"；调用方 free
char *db_mail_template_one_json(long id);

// 模板编码是否已存在（findByCode，编辑排除自身 exclude_id）。存在返回 true
bool db_mail_template_code_exists(const char *code, long exclude_id);

// 新增/编辑模板：id<=0 新增，否则编辑（校验存在）
db_result_t db_mail_template_add_or_update(long id, const char *code, const char *name, const char *nickname,
                                           const char *title, const char *content, long account_id,
                                           const char *status, const char *remark, const char *cu_by);

// 删除模板（硬删，IN(...) 一条 SQL）
db_result_t db_mail_template_delete(const long *ids, int count);

// ========== 日志 / 发送 ==========

// 日志列表分页：toMail(Like) + sendStatus(=)，order by id DESC。返回 { rows, total } data JSON；调用方 free
char *db_mail_log_list_json(const char *to_mail, const char *send_status, int page_num, int page_size);

// send 流程用：按 code 取启用模板（status='0'）；found 写回。out_* 缓冲由调用方提供
typedef struct {
  long id;
  long account_id;
  char nickname[64];
  char title[256];
  char *content;  // malloc，调用方 free（正文可能较大）
  bool found;
} mail_template_row_t;
mail_template_row_t db_mail_template_by_code(const char *code);

// send 流程用：按 id 取启用账号（status='0'）；found 写回（password 为明文，发送器用）
typedef struct {
  long id;
  char mail[128];
  char username[128];
  char password[256];
  char host[128];
  long port;
  char ssl[4];
  bool found;
} mail_account_row_t;
mail_account_row_t db_mail_account_by_id(long id);

// 落一条发送日志（send_status '1'成功 '2'失败，error_msg 截断 512）。返回新增 id（失败 <0）
long db_mail_log_insert(long account_id, long template_id, const char *template_code, const char *to_mail,
                        const char *title, const char *content, const char *send_status, const char *error_msg);

#endif

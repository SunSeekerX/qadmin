// 社交登录 social_client / social_user / social_user_bind CRUD 查询声明（db_social.c 落地）
// 列名/逻辑逐字对齐 NestJS sys_social.service.ts；与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）
// client_secret 列明文存储 + 列表/详情出参打码不回明文：共库部署下其他后端直接读该值发 OAuth，不可加密。对齐 NestJS（@Sensitive 仅输出脱敏）
// 用户输入一律 db_escape 转义；这些表无 tenant_id 列，不做租户过滤
#ifndef QADMIN_DB_SOCIAL_H
#define QADMIN_DB_SOCIAL_H

#include <stdbool.h>
#include "common/db_rbac.h"  // db_result_t

// ========== 客户端配置 ==========

// 客户端列表分页：name(Like) + status(=)，order by create_time。client_secret 打码。
// 返回 { rows, total } data JSON；调用方 free
char *db_social_client_list_json(const char *name, const char *status, int page_num, int page_size);

// 单客户端（findById），client_secret 打码。返回 data JSON（不存在返回 "null"）；调用方 free
char *db_social_client_one_json(long id);

// 新增客户端（client_secret 明文落库）
db_result_t db_social_client_add(const char *name, const char *type, const char *client_id,
                                 const char *client_secret, const char *authorize_url, const char *token_url,
                                 const char *user_info_url, const char *scope, const char *openid_field,
                                 const char *nickname_field, const char *avatar_field, const char *status,
                                 const char *cu_by);

// 编辑客户端（校验存在）。client_secret 打码值/空串视为不修改保持原值，否则明文落库
db_result_t db_social_client_update(long id, const char *name, const char *type, const char *client_id,
                                    const char *client_secret, const char *authorize_url, const char *token_url,
                                    const char *user_info_url, const char *scope, const char *openid_field,
                                    const char *nickname_field, const char *avatar_field, const char *status,
                                    const char *update_by);

// 删除客户端（硬删，IN(...) 一条 SQL）
db_result_t db_social_client_delete(const long *ids, int count);

// 取启用客户端（status='0'）明文配置，用于构建授权地址。
// 找到返回 true 并填充 authorize_url/client_id/scope（各 out 缓冲）
bool db_social_client_authorize_params(const char *type, char *client_id, int cid_size,
                                       char *authorize_url, int au_size, char *scope, int scope_size);

// ========== 绑定 ==========

// 我的社交绑定列表（user_id），返回 data JSON 数组；调用方 free
char *db_social_my_binds_json(long user_id);

// 解绑：DELETE social_user_bind WHERE user_id AND client_type
db_result_t db_social_unbind(long user_id, const char *type);

#endif

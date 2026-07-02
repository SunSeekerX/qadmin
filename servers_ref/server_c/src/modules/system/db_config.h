// sys_config / sys_dict_type / sys_dict_data CRUD 查询封装（config/dict 模块）
// 与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）；表间关联程序做、无外键、无 ORM
// 列名/逻辑逐字对齐 NestJS sys_config.service.ts / sys_dict.service.ts
// 用户输入一律走内部 escape 转义；返回 JSON 串者调用方 free
//
// 缓存/广播由 handler 层做（读穿透回填 + del + INCR version + PUBLISH refresh），db 层只碰 MySQL
#ifndef QADMIN_DB_CONFIG_H
#define QADMIN_DB_CONFIG_H

#include <stdbool.h>

#include "common/db_rbac.h" // db_result_t

// ========== 参数配置 sys_config ==========

// 分页列表：返回 { rows:[...], total } 的 data JSON。begin/end 为 UTC 串（可空）
char *db_config_list_json(const char *config_name, const char *config_key, const char *config_type,
                          const char *begin_utc, const char *end_utc, int page_num, int page_size);

// 通过 configId 查单条，返回对象 JSON（不存在返回 "null"），调用方 free
char *db_config_one_json(long config_id);

// 通过 configKey 查 configValue（不存在返回空串），写入 out
char *db_config_value_by_key(const char *config_key, char *out, int out_size);

// configKey 是否已存在（exclude_id>0 时排除该 id）
bool db_config_key_exists(const char *config_key, long exclude_id);

// 新增/编辑：config_id>0 走编辑。out.affected = 主键。out.ok=false 时 out.err 填业务错误
// 返回时通过 out_old_key 回写「编辑前的旧 configKey」（用于缓存失效旧键），无旧键写空串
db_result_t db_config_add_or_update(long config_id, const char *config_name, const char *config_key,
                                    const char *config_value, const char *config_type,
                                    const char *remark, const char *cu_by, bool is_update,
                                    char *out_old_key, int old_key_size);

// 按 id 列表删除，回写命中行的 configKey 列表（供缓存失效）到 out_keys（最多 max 个），返回写入数量
int db_config_delete(const long *ids, int count, char out_keys[][128], int max);

// ========== 字典类型 sys_dict_type ==========

// 分页列表：返回 { rows:[...], total }。begin/end UTC 串可空
char *db_dict_type_list_json(const char *dict_name, const char *dict_type, const char *status,
                             const char *begin_utc, const char *end_utc, int page_num, int page_size);

// 全部字典类型（optionselect，无分页），返回数组 JSON
char *db_dict_type_all_json(void);

// 通过 dict_id 查单条，返回对象 JSON（不存在 "null"）
char *db_dict_type_one_json(long dict_id);

// dictType 是否已存在（exclude_id>0 排除该 id）
bool db_dict_type_exists(const char *dict_type, long exclude_id);

// 新增/编辑字典类型：dict_id>0 走编辑
db_result_t db_dict_type_add_or_update(long dict_id, const char *dict_name, const char *dict_type,
                                       const char *status, const char *remark, const char *cu_by,
                                       bool is_update);

// 删除字典类型（按 id 列表）。若任一类型下存在字典数据则整体拒绝（err 填提示），不删除
db_result_t db_dict_type_delete(const long *ids, int count);

// ========== 字典数据 sys_dict_data ==========

// 分页列表（按 dictType 关联）：返回 { rows:[...], total }
char *db_dict_data_list_json(const char *dict_type, const char *dict_label, const char *status,
                             int page_num, int page_size);

// 通过 dictType 取启用字典数据数组 JSON（缓存回填用，排除停用），调用方 free
char *db_dict_data_by_type_json(const char *dict_type);

// 通过 dictCode 查单条（含 dictType 字段），返回对象 JSON（不存在 "null"）
char *db_dict_data_one_json(long dict_code);

// 同一 dictType 下 dictValue 是否已存在（exclude_code>0 排除该 code）
bool db_dict_data_value_exists(const char *dict_type, const char *dict_value, long exclude_code);

// dictType 是否存在（新增字典数据前校验）
bool db_dict_type_name_exists(const char *dict_type);

// 新增/编辑字典数据：dict_code>0 走编辑。dict_type 用于解析 dict_type_dict_id
db_result_t db_dict_data_add_or_update(long dict_code, const char *dict_type, long dict_sort,
                                       const char *dict_label, const char *dict_value,
                                       const char *css_class, const char *list_class,
                                       const char *is_default, const char *status,
                                       const char *remark, const char *cu_by, bool is_update);

// 删除字典数据（按 code 列表）
db_result_t db_dict_data_delete(const long *codes, int count);

#endif

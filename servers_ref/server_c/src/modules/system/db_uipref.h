// sys_ui_pref 单表偏好 + sys_config 取值（ui_pref / i18n 模块用）
// 与 db.c 共用同一 MySQL 连接 + 锁（见 db_internal.h）
#ifndef QADMIN_DB_UIPREF_H
#define QADMIN_DB_UIPREF_H

#include <stdbool.h>

// 读取用户分页偏好映射 {位置key: pageSize}
// 返回 malloc 的 JSON 对象串（调用方 free）；无行/为空/解析失败返回 "{}"
char *db_uipref_get_pagination(long user_id);

// 保存单个位置选择的 pageSize（读-改-写整张 JSON 映射）
// key 为用户输入（已转义）；成功返回 true
bool db_uipref_set_pagination(long user_id, const char *key, long size);

// 读取 sys_config 配置值（config_key 为程序常量，无需转义）
// 返回 malloc 串（调用方 free）；未命中返回 NULL
char *db_config_value(const char *config_key);

#endif

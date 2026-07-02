// sys_tenant / sys_tenant_package CRUD 查询封装（与 db.c 共用同一 MySQL 连接 + 锁，见 db_internal.h）
// 列名/逻辑逐字对齐 NestJS sys_tenant.service.ts + sys_tenant_package.service.ts
// 软删 del_flag '0'存在/'2'删除；package menu_ids 为 JSON 数组列；关联表 sys_role_menu/sys_user_role 程序写入
// 用户输入一律 db_escape 转义；程序数据(id 数组)直接拼
// 租户/套餐为平台级资源(@TenantIgnore)，查询不按租户过滤
//
// 复用 db_rbac.h 的 db_result_t（同一轻量结果结构，避免重复定义）

#ifndef QADMIN_DB_TENANT_H
#define QADMIN_DB_TENANT_H

#include <stdbool.h>
#include "common/db_rbac.h"

// ========== 租户套餐 sys_tenant_package ==========

// 套餐分页：del_flag='0' + name(Like)/status(=)；含 menuIds 数组。调用方 free
char *db_package_list_json(const char *name, const char *status, int page_num, int page_size);

// 单套餐详情（含 menuIds）；不存在返回 "null"。调用方 free
char *db_package_one_json(long package_id);

// 启用套餐列表 [{packageId,name}]（del_flag='0' status='0'）。调用方 free
char *db_package_enabled_list_json(void);

// 新增套餐（校验 name 重复）。menu_ids 为程序数组
db_result_t db_package_add(const char *name, const char *status, const long *menu_ids, int menu_count, const char *create_by);

// 编辑套餐（校验 name 重复）。*menu_changed 置 1 表示 menu_ids 较旧值有变（调用方据此级联）
db_result_t db_package_update(long package_id, const char *name, const char *status,
                              const long *menu_ids, int menu_count, const char *update_by, int *menu_changed);

// 软删套餐（调用方已校验无租户在用）
db_result_t db_package_delete(const long *package_ids, int count, const char *update_by);

// 校验套餐合法（存在/未停用）：找到且 status!='1' 返回 true，并把 menu_ids 写入 out（最多 max）返回数量到 *out_count
// 不存在 / 停用：返回 false（*reason 填 "NOT_EXIST" / "DISABLED"，*name 填套餐名）
bool db_package_valid(long package_id, long *out, int max, int *out_count, char *reason, char *name, int name_size);

// 取套餐 menu_ids（编辑租户级联用）。写入 out（最多 max），返回数量；套餐不存在返回 -1
int db_package_menu_ids(long package_id, long *out, int max);

// 套餐名是否已存在（del_flag='0'；exclude_id>0 排除自身）
bool db_package_name_exists(const char *name, long exclude_id);

// ========== 租户 sys_tenant ==========

// 租户分页：del_flag='0' + name(Like)/status(=)。调用方 free
char *db_tenant_list_json(const char *name, const char *status, int page_num, int page_size);

// 单租户详情；不存在返回 "null"。调用方 free
char *db_tenant_one_json(long tenant_id);

// 启用租户列表 [{tenantId,name}]（登录下拉，del_flag='0' status='0'，按 create_time 升序）。调用方 free
char *db_tenant_simple_list_json(void);

// 校验租户合法（存在/未停用/未过期）。系统租户(0)恒合法。
// 合法返回 NULL；否则返回 errCode 静态串("TENANT_NOT_EXIST"/"TENANT_DISABLED"/"TENANT_EXPIRED")
const char *db_tenant_valid(long tenant_id);

// 统计租户现有用户数（del_flag='0'），用于账号上限校验
long db_tenant_user_count(long tenant_id);

// 取租户账号数上限（account_count，0=不限）；租户不存在返回 0
long db_tenant_account_limit(long tenant_id);

// 按域名取启用租户编号（不存在返回 -1）
long db_tenant_id_by_website(const char *website);

// 按租户名取启用租户编号（不存在返回 -1）
long db_tenant_id_by_name(const char *name);

// 统计仍在使用某套餐的租户数（del_flag='0'）
long db_tenant_count_by_package(long package_id);

// 租户名是否已存在（del_flag='0'；exclude_id>0 排除自身）
bool db_tenant_name_exists(const char *name, long exclude_id);

// 绑定域名是否已被占用（空域名跳过；del_flag='0'；exclude_id>0 排除自身）
bool db_tenant_website_exists(const char *website, long exclude_id);

// 新增租户事务：建租户 → 建租户管理员角色(tenant_admin) + 角色菜单 → 建管理员用户(密码已 bcrypt) + 用户角色 → 回填 contact_user_id
// menu_ids 为套餐可用菜单（程序数组，内部按 sys_menu 存在性过滤）。成功时 affected=新租户编号
db_result_t db_tenant_create(const char *name, const char *contact_name, const char *contact_mobile,
                             const char *website, const char *status, long package_id,
                             const char *expire_time, long account_count,
                             const char *admin_username, const char *admin_password_hash,
                             const char *create_by, const long *menu_ids, int menu_count);

// 编辑租户。*package_changed 置 1 表示 package_id 较旧值有变（调用方据此级联）；
// *is_system 置 1 表示目标是系统租户(package_id=0，禁改)。不存在返回 ok=false err 填
db_result_t db_tenant_update(long tenant_id, const char *name, const char *contact_name, const char *contact_mobile,
                             const char *website, const char *status, long package_id,
                             const char *expire_time, long account_count, const char *update_by,
                             int *package_changed, int *is_system);

// 软删租户（del_flag='2'）。遇系统租户(package_id=0) 返回 ok=false err 填
db_result_t db_tenant_delete(const long *tenant_ids, int count, const char *update_by);

// 套餐菜单变更级联：更新某租户下角色权限（管理员角色替换为套餐菜单，其他角色取交集）
void db_tenant_update_role_menu(long tenant_id, const long *menu_ids, int menu_count);

// 套餐菜单变更级联入口：更新所有使用该套餐的租户
void db_tenant_on_package_menu_change(long package_id, const long *menu_ids, int menu_count);

// 读 sys_config 配置值到 out（租户自助注册开关/默认套餐用）；找到返回 true
bool db_sys_config_value(const char *config_key, char *out, int out_size);

#endif

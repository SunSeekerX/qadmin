// RBAC CRUD 查询封装（user/role/menu/dept）。与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）
// 表间关联程序做、无外键；软删 del_flag '0'存在/'2'删除；关联表 delete+insert（不 update）
// 用户输入一律走内部 escape 转义；程序数据（id 数组等）直接拼
// 列名/逻辑逐字对齐 NestJS sys_*.service.ts；返回 JSON 串者调用方 free
//
// 多租户：tenant_id<0 表示不过滤（TENANT_ENABLE=false）；>=0 按该租户过滤/落号

#ifndef QADMIN_DB_RBAC_H
#define QADMIN_DB_RBAC_H

#include <stdbool.h>

// ===== 通用结果：操作类查询的轻量返回 =====
typedef struct {
  bool ok;            // 执行成功
  long affected;      // 影响行数 / 新增主键
  char err[128];      // 业务错误信息（如「用户名已存在」），ok=false 时填
} db_result_t;

// ========== 用户 ==========

// 用户列表分页（dataScope 为 authz 拼好的 WHERE 片段，可空；tenant_id<0 不过滤）
// 过滤：del_flag='0' + userName/phonenumber(Like)/status(=)/deptId(mpath子树)/create_time范围
// 返回 { rows:[...], total } 的 data JSON（含 dept 关联名），调用方 free
char *db_user_list_json(const char *user_name, const char *phonenumber, const char *status,
                        long dept_id, const char *begin_utc, const char *end_utc,
                        const char *data_scope_sql, long tenant_id,
                        int page_num, int page_size);

// 用户名是否已存在（del_flag='0'，租户过滤；exclude_user_id>0 时排除自身）。存在返回 true
bool db_user_name_exists(const char *user_name, long tenant_id, long exclude_user_id);

// 单用户详情（含 deptId/postIds/roleIds/posts/roles），返回 ResSysUserInfoDto 形态 data JSON；调用方 free
// posts/roles 为全量下拉列表；user 含其已选 deptId/postIds/roleIds
char *db_user_info_json(long user_id, long tenant_id, const char *data_scope_sql);

// 新增用户表单选项：{ posts:[全量岗位], roles:[全量角色] }（对齐 getPostAndRole）；调用方 free
char *db_user_options_json(long tenant_id);

// 个人资料：{ user:{...含 posts/roles/dept}, postGroup, roleGroup }（对齐 profile）；调用方 free
char *db_user_profile_json(long user_id, long tenant_id);

// 更新个人资料（nickName/phonenumber/email/sex），按 user_id + 租户过滤
db_result_t db_user_update_profile(long user_id, const char *nick_name, const char *phonenumber,
                                   const char *email, const char *sex, long tenant_id);

// 更新自己的密码（password_hash 已 bcrypt）
db_result_t db_user_self_pwd(long user_id, const char *password_hash, long tenant_id);
// 更新个人头像（仅 avatar 列），按 user_id + 租户过滤
db_result_t db_user_update_avatar(long user_id, const char *avatar, long tenant_id);
// 取用户密码 hash（updateSelfPwd 校验旧密码用）。写入 out，找到返回 true
bool db_user_password(long user_id, long tenant_id, char *out, int out_size);

// 新增用户：user_json 为已校验的用户字段(含 bcrypt 后的 password)，post_ids/role_ids 为程序数组
// 落 create_by/update_by=create_by、create_time/update_time=now、tenant_id
db_result_t db_user_add(const char *user_name, const char *nick_name, const char *password_hash,
                        const char *email, const char *phonenumber, const char *sex,
                        const char *status, const char *remark, long dept_id,
                        const char *create_by, long tenant_id,
                        const long *post_ids, int post_count, const long *role_ids, int role_count);

// 编辑用户：按 user_id 更新基本字段 + 重建 post/role 关联（delete+insert）
db_result_t db_user_update(long user_id, const char *nick_name, const char *email,
                           const char *phonenumber, const char *sex, const char *status,
                           const char *remark, long dept_id, const char *update_by, long tenant_id,
                           const long *post_ids, int post_count, const long *role_ids, int role_count);

// 软删用户（del_flag='2'），program ids，IN(...) 一条 SQL；租户过滤
db_result_t db_user_delete(const long *user_ids, int count, const char *update_by, long tenant_id);

// 重置密码（password_hash 已 bcrypt），租户过滤
db_result_t db_user_reset_pwd(long user_id, const char *password_hash, const char *update_by, long tenant_id);

// 改状态
db_result_t db_user_change_status(long user_id, const char *status, const char *update_by, long tenant_id);

// 查询用户被分配角色 + 全部角色（带 flag），返回 { roles:[...], user } data JSON；调用方 free
char *db_user_auth_role_json(long user_id, long tenant_id);

// 分配角色：重建 sys_user_role（delete+insert）
db_result_t db_user_update_auth_role(long user_id, const long *role_ids, int role_count,
                                     const char *update_by, long tenant_id);

// 某用户是否属于当前租户且未删除
bool db_user_exists_in_tenant(long user_id, long tenant_id);

// 这些角色下的所有用户 id（角色/数据权限变更后失效登录态用）。写入 out（最多 max），返回数量
int db_user_ids_by_roles(const long *role_ids, int role_count, long *out, int max);

// ========== 角色 ==========

// 角色列表分页：del_flag='0' + roleName/roleKey(Like)/status(=)/create_time范围；租户过滤
char *db_role_list_json(const char *role_name, const char *role_key, const char *status,
                        const char *begin_utc, const char *end_utc, long tenant_id,
                        int page_num, int page_size);

// 单角色（findById），返回 data JSON（null 则返回 "null"）；调用方 free
char *db_role_one_json(long role_id, long tenant_id);

// 新增/编辑角色：role_id<=0 新增，否则编辑；重建 sys_role_menu
db_result_t db_role_add_or_update(long role_id, const char *role_name, const char *role_key,
                                  long role_sort, const char *status, const char *remark,
                                  int menu_check_strictly, const char *create_or_update_by,
                                  long tenant_id, const long *menu_ids, int menu_count);

// 软删角色
db_result_t db_role_delete(const long *role_ids, int count, const char *update_by, long tenant_id);

// 改状态
db_result_t db_role_change_status(long role_id, const char *status, const char *update_by, long tenant_id);

// 分配数据权限：更新 data_scope + dept_check_strictly + 重建 sys_role_dept
db_result_t db_role_data_scope(long role_id, const char *data_scope, int dept_check_strictly,
                               const char *update_by, long tenant_id, const long *dept_ids, int dept_count);

// 角色是否超管（role_key='admin' 或 role_id=1），用于保护校验
bool db_role_is_super(long role_id);

// roleKey 在租户内(del_flag='0')是否已存在（新增排重）。tenant_id<0 不按租户过滤
bool db_role_key_exists(const char *role_key, long tenant_id);
// 同上但排除自身 role_id（更新排重，防把当前角色改成与他人相同 roleKey）
bool db_role_key_exists_excluding(const char *role_key, long tenant_id, long exclude_role_id);

// 角色下用户分页（allocated）；reverse=true 取不在该角色下的用户（unallocated）
char *db_role_alloc_user_list_json(long role_id, bool reverse, const char *user_name,
                                   const char *phonenumber, long tenant_id, int page_num, int page_size);

// 取消用户角色授权：DELETE sys_user_role WHERE role_id AND user_id IN(...)
db_result_t db_role_cancel_users(long role_id, const long *user_ids, int count, long tenant_id);

// 给角色加用户：INSERT sys_user_role（一条多值）
db_result_t db_role_select_users(long role_id, const long *user_ids, int count, long tenant_id);

// ========== 菜单 ==========

// 菜单列表（filters menuName/status），返回 data JSON 数组（扁平，含 parentId）；调用方 free
char *db_menu_list_json(const char *menu_name, const char *status);

// 单菜单原始（findRawById），data JSON；调用方 free
char *db_menu_one_json(long menu_id);

// 菜单树 treeselect（{id,label,parentId} 建树）；调用方 free
char *db_menu_treeselect_json(void);

// 排除自身及子树的菜单列表（outList）；调用方 free
char *db_menu_out_list_json(long menu_id);

// 角色的菜单 checkedKeys（菜单 id 数组 JSON）；调用方 free
char *db_menu_checked_keys_json(long role_id);

// 新增/编辑菜单（含 mpath 维护、防挂到自身子树）。menu_id<=0 新增
db_result_t db_menu_add_or_update(long menu_id, long parent_id, const char *menu_name, long order_num,
                                  const char *path, const char *component, const char *query_str,
                                  int is_frame, const char *menu_type, const char *visible,
                                  const char *status, const char *perms, const char *icon,
                                  const char *is_cache, const char *remark, const char *cu_by);

// 菜单是否有子菜单
bool db_menu_has_children(long menu_id);

// 删除菜单（解绑 sys_role_menu 后物理删除）。返回受影响用户 id 写入 out（最多 max），out_count 填数量
db_result_t db_menu_delete(long menu_id, long *out, int max, int *out_count);

// 持有该菜单(含子树)的用户 id（缓存失效用）。写入 out（最多 max），返回数量
int db_menu_affected_user_ids(long menu_id, long *out, int max);

// ========== 部门 ==========

// 部门列表（filters deptName/status，del_flag='0'，租户过滤）；调用方 free
char *db_dept_list_json(const char *dept_name, const char *status, long tenant_id);

// 单部门原始（findRawById）；调用方 free
char *db_dept_one_json(long dept_id, long tenant_id);

// 部门树 treeselect（可选 dataScope WHERE 片段 + 关联 createBy=user.userName）；调用方 free
char *db_dept_treeselect_json(const char *data_scope_sql, long tenant_id, bool by_org);

// 排除自身及子树（outList）；调用方 free
char *db_dept_out_list_json(long dept_id, long tenant_id);

// 角色的部门 checkedKeys；调用方 free
char *db_dept_checked_keys_json(long role_id, long tenant_id);

// 新增/编辑部门（mpath 维护、防挂到自身子树）。dept_id<=0 新增
db_result_t db_dept_add_or_update(long dept_id, long parent_id, const char *dept_name, long order_num,
                                  const char *leader, const char *phone, const char *email,
                                  const char *status, const char *remark, const char *cu_by, long tenant_id);

// 部门是否有子部门（del_flag='0'，租户过滤）
bool db_dept_has_children(long dept_id, long tenant_id);

// 软删部门
db_result_t db_dept_delete(long dept_id, const char *update_by, long tenant_id);

#endif

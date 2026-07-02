// MySQL 封装（libmysqlclient）。骨架阶段单连接 + 互斥锁串行化
// 登录垂直切片所需的查询封装在此（用户/角色/菜单/部门），表间关联程序做、无外键、无 ORM
// SQL 用户输入一律 mysql_real_escape_string 转义，禁裸拼

#ifndef QADMIN_DB_H
#define QADMIN_DB_H

#include <stdbool.h>

// 初始化全局 MySQL 连接，失败 exit(1)
void db_init(void);

// ===== 登录鉴权用结构 =====

// findOneByUsername 的结果（登录校验：排除停用/删除，按租户过滤）
typedef struct {
  long user_id;
  char password[128];  // bcrypt hash
  long tenant_id;
  bool found;
} db_login_user_t;

// findAuthRow 的结果（token 校验回源：真实租户 + 状态）
typedef struct {
  long tenant_id;
  char status[4];      // '0'正常 '1'停用
  char del_flag[4];    // '0'存在 '2'删除
  bool found;
} db_auth_row_t;

// getInfo / getRouters 用的用户基本信息
typedef struct {
  long user_id;
  char user_name[64];
  char nick_name[64];
  long dept_id;        // 0 表示无部门
  char dept_name[64];
  char avatar[256];    // 头像 URL（前端导航栏头像）
  char email[128];
  char phonenumber[32];
  char sex[2];
  bool found;
} db_user_info_t;

// 按用户名查登录用户（del_flag='0' AND status='0'，tenant_enable 时按 tenant_id 过滤）
// tenant_id<0 表示不按租户过滤
db_login_user_t db_find_login_user(const char *username, long tenant_id);

// 按 userId 查鉴权行（忽略租户过滤，读真实租户与状态）
db_auth_row_t db_find_auth_row(long user_id);

// 按 userId 查用户信息（del_flag='0' AND status='0'，含部门名）
db_user_info_t db_find_user_info(long user_id);

// 查 allow_multi_session（1=允许多会话）
bool db_user_allow_multi_session(long user_id);

// 查用户的 role_key 列表，写入 out_keys（最多 max 个），返回数量
int db_find_role_keys(long user_id, char out_keys[][64], int max);

// 查用户的 role_id 列表，写入 out_ids（最多 max 个），返回数量
int db_find_role_ids(long user_id, long *out_ids, int max);

// 查用户的完整角色对象数组 JSON（{roleId, roleKey, dataScope}），写入 qadmin:admin:roles 供 DataScope 使用
// 对齐 NestJS getInfo 缓存的 user.roles 对象数组（同源基座 Go 存 {roleId,roleKey,dataScope}）
// 返回 malloc 的 JSON 数组串，调用方 free
char *db_find_role_objs_json(long user_id);

// 是否为 admin（拥有 role_key='admin' 的角色）
bool db_user_is_admin(long user_id);

// 按角色 id 列表查去重权限标识，结果 JSON 数组串写入调用方 buf（malloc 返回，调用方 free）
// role_ids 为程序传入（非用户输入，无需转义）
char *db_perms_by_roles_json(const long *role_ids, int role_count);

// 构建当前用户的菜单路由树 JSON（getRouters）。is_admin 时取全部 M/C 菜单
// 返回 malloc 的 JSON 数组串，调用方 free。骨架阶段返回扁平/简化树（见 knownGaps）
char *db_router_tree_json(bool is_admin, const long *role_ids, int role_count);

#endif

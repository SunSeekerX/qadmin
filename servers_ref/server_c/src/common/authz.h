// RBAC 鉴权辅助：权限串守卫 + 数据权限(dataScope) WHERE 片段构建
// 逐字对齐 NestJS RolePermissionAuthGuard (guards.ts) + DataScopeInterceptor (interceptors.ts)
//
// 用法：system 端点在 router 层先跑 auth_guard(JWT) 注入 ctx->auth_user_id，
// 再在 handler 入口调 authz_require(...) 判权限串；列表端点可选调 authz_data_scope(...) 拼 WHERE。

#ifndef QADMIN_AUTHZ_H
#define QADMIN_AUTHZ_H

#include "common/http.h"

// OR/AND 逻辑（对齐 LogicalEnum：or=0 some / and=1 every）
typedef enum { AUTHZ_OR = 0, AUTHZ_AND = 1 } authz_logical_t;

// 权限串守卫：读 qadmin:admin:permissions:{userId}，god-mode(含 '*:*:*') 放行，
// 否则按 OR/AND 匹配 perms 集合。
// 通过返回 NULL；缓存缺失返回 "SESSION_EXPIRED"(401)；权限不足返回 "FORBIDDEN"(403)
const char *authz_require(http_ctx_t *ctx, const char *const *perms, int perm_count, authz_logical_t logical);

// 超管角色守卫：读 qadmin:admin:roles:{userId}，含 roleKey=='admin' 通过返回 NULL；
// 否则 "FORBIDDEN"(403)；缓存缺失 "SESSION_EXPIRED"(401)。对齐 NestJS @RequiresRoles('admin')
const char *authz_require_admin_role(http_ctx_t *ctx);

// 数据权限：据用户角色 data_scope 拼 WHERE 片段写入 out（含外层括号，如 "(user2.user_id = 3)"）。
// admin 角色或 data_scope='1' → out 置空串(不过滤)。fail-closed：非 admin 无规则 → 仅本人。
// 别名白名单校验失败(防注入)返回 false；缓存缺失返回 false（调用方应已先过 authz_require）
// 成功返回 true（out 可能为空串表示不过滤）
int authz_data_scope(http_ctx_t *ctx, const char *dept_alias, const char *user_alias, char *out, int out_size);

// 取当前登录用户名（create_by/update_by 用），读 qadmin:admin:name:{userId}。
// 写入 out；缓存缺失写空串。返回 out
char *authz_current_user_name(http_ctx_t *ctx, char *out, int out_size);

// 角色/菜单/数据权限/用户角色变更后，失效相关用户登录态缓存并自增版本号
// 逐字对齐 NestJS clearUserSessionCache（删 token/权限/角色/资料/在线 + version 自增）
void authz_clear_user_session_cache(long user_id);

#endif

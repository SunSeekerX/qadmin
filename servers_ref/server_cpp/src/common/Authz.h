// 权限守卫 + 数据权限 — 逐字对齐 NestJS guards.ts RolePermissionAuthGuard + interceptors.ts DataScopeInterceptor
// 守卫做成「JwtAuthFilter 后在 handler 入口内联调用」：Drogon filter 经宏注册无法携带每端点权限串，
// 故权限串由 controller 显式传入（与 C# 的 [RequiresPermissions] attribute 等价，挂点在 handler 起始）
// 读 Redis 缓存判 god-mode(admin/*:*:*) + OR/AND；数据权限按角色 data_scope 拼 WHERE 片段（别名白名单防注入）

#pragma once

#include <drogon/HttpRequest.h>
#include <json/json.h>

#include <algorithm>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include "common/I18nCatalog.h"
#include "common/RedisKeys.h"
#include "common/RedisUtil.h"
#include "common/DbUtil.h"

namespace Authz {

enum class Logical { kOr, kAnd };

// 解析 JSON 字符串数组（permissions / role_keys 缓存）；失败返回空
inline std::vector<std::string> parseStringArray(const std::string& raw) {
  std::vector<std::string> out;
  Json::Value root;
  Json::Reader reader;
  if (!reader.parse(raw, root) || !root.isArray()) return out;
  for (const auto& v : root) out.push_back(v.asString());
  return out;
}

// ===== 权限校验（对齐 RolePermissionAuthGuard 的纯权限分支）=====
// permissions 缓存缺失 → 401(会话过期)；含 *:*:* 放行；否则 OR(some)/AND(every) 匹配；不足 → 暂无权限(默认 500/HTTP200)
inline void checkPermission(const drogon::HttpRequestPtr& req, const std::vector<std::string>& need,
                            Logical logical, const std::string& lang) {
  if (need.empty()) return;
  long userId = DbUtil::currentUserId(req);
  auto raw = RedisUtil::get(RedisKeys::adminPermissions(userId));
  if (!raw) throw I18n::bizError("SESSION_EXPIRED", lang);
  auto perms = parseStringArray(*raw);
  std::set<std::string> permSet(perms.begin(), perms.end());
  // god-mode：*:*:* 放行所有（admin 角色登录时 getInfo 已写入 *:*:*，与 role_keys=admin 等价）
  if (permSet.count("*:*:*")) return;
  bool ok = logical == Logical::kOr
                ? std::any_of(need.begin(), need.end(), [&](const std::string& p) { return permSet.count(p) > 0; })
                : std::all_of(need.begin(), need.end(), [&](const std::string& p) { return permSet.count(p) > 0; });
  // 权限不足：默认 500 / HTTP200，文案与 common.forbidden 一致（对齐 NestJS new ApiException('暂无权限访问，请联系管理员')）
  if (!ok) throw ApiException(I18n::t("common.forbidden", lang), 500);
}

// 单权限串便捷重载
inline void checkPermission(const drogon::HttpRequestPtr& req, const std::string& perm, const std::string& lang) {
  checkPermission(req, std::vector<std::string>{perm}, Logical::kOr, lang);
}

// ===== 角色校验（对齐 RolePermissionAuthGuard 的角色分支 + god-mode）=====
// role_keys/permissions 缓存两者皆无 → 401；含 admin 角色或 *:*:* 放行；否则 OR 匹配 need；不足 → 暂无权限
// 数据库行浏览等敏感端点用 @RequiresRoles('admin')，对齐 NestJS mon_database/mon_diagnostics 控制器
inline void checkRole(const drogon::HttpRequestPtr& req, const std::vector<std::string>& need, const std::string& lang) {
  if (need.empty()) return;
  long userId = DbUtil::currentUserId(req);
  auto roleRaw = RedisUtil::get(RedisKeys::adminRoleKeys(userId));
  auto permRaw = RedisUtil::get(RedisKeys::adminPermissions(userId));
  if (!roleRaw && !permRaw) throw I18n::bizError("SESSION_EXPIRED", lang);  // 两者皆无才算会话过期
  std::set<std::string> roleSet, permSet;
  if (roleRaw) {
    auto roles = parseStringArray(*roleRaw);
    roleSet.insert(roles.begin(), roles.end());
  }
  if (permRaw) {
    auto perms = parseStringArray(*permRaw);
    permSet.insert(perms.begin(), perms.end());
  }
  // god-mode：admin 角色或 *:*:* 任一即放行（口径与权限校验一致）
  if (roleSet.count("admin") || permSet.count("*:*:*")) return;
  bool ok = std::any_of(need.begin(), need.end(), [&](const std::string& r) { return roleSet.count(r) > 0; });
  if (!ok) throw ApiException(I18n::t("common.forbidden", lang), 500);
}

inline void checkRole(const drogon::HttpRequestPtr& req, const std::string& role, const std::string& lang) {
  checkRole(req, std::vector<std::string>{role}, lang);
}

// ===== 数据权限（字节级复刻 interceptors.ts setDataScope）=====
// 返回追加到 WHERE 的片段（含外层括号），空串=不追加过滤（全部数据 / admin 走 fail-closed 自引用）
// 别名白名单校验防注入；roles 缓存缺失 → 401
inline std::string dataScope(const drogon::HttpRequestPtr& req, const std::string& deptAlias,
                             const std::string& userAlias, const std::string& lang) {
  static const std::regex aliasPattern("^[a-zA-Z][a-zA-Z0-9_]*$");
  if (!std::regex_match(deptAlias, aliasPattern) || !std::regex_match(userAlias, aliasPattern)) {
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
  long userId = DbUtil::currentUserId(req);
  auto rolesRaw = RedisUtil::get(RedisKeys::adminRoles(userId));
  if (!rolesRaw) throw I18n::bizError("SESSION_EXPIRED", lang);

  Json::Value roles;
  Json::Reader reader;
  if (!reader.parse(*rolesRaw, roles) || !roles.isArray()) roles = Json::Value(Json::arrayValue);

  // admin 角色：跳过循环（最终走 fail-closed 自引用，对齐 NestJS 现状）
  bool isAdmin = false;
  for (const auto& role : roles)
    if (role["roleKey"].asString() == "admin") isAdmin = true;

  std::string sqlString;
  if (!isAdmin) {
    auto deptIdRaw = RedisUtil::get(RedisKeys::adminDeptId(userId));
    if (!deptIdRaw) throw I18n::bizError("SESSION_EXPIRED", lang);
    bool hasDept = !deptIdRaw->empty();
    std::string deptId = hasDept ? *deptIdRaw : "";
    std::string uid = std::to_string(userId);
    for (const auto& role : roles) {
      std::string ds = role["dataScope"].asString();
      long roleId = role["roleId"].asInt64();
      if (ds == "1") {
        return "";  // 全部数据权限：不追加过滤
      } else if (ds == "2") {
        sqlString += " OR " + deptAlias + ".dept_id IN ( SELECT dept_id FROM sys_role_dept WHERE role_id = " +
                     std::to_string(roleId) + " )";
      } else if (ds == "3") {
        sqlString += hasDept ? " OR " + deptAlias + ".dept_id = " + deptId : " OR " + userAlias + ".user_id = " + uid;
      } else if (ds == "4") {
        sqlString += hasDept ? " OR " + deptAlias +
                                   ".dept_id IN ( SELECT dept_id FROM sys_dept WHERE concat('.',mpath) like '%." +
                                   deptId + ".%')"
                             : " OR " + userAlias + ".user_id = " + uid;
      } else if (ds == "5") {
        sqlString += " OR " + userAlias + ".user_id = " + uid;
      }
    }
  }
  // fail-closed：非 admin 无任何规则（及 admin 跳过循环后）只能看自己（对齐 NestJS）
  if (sqlString.empty()) sqlString = " OR " + userAlias + ".user_id = " + std::to_string(userId);
  return "(" + sqlString.substr(4) + ")";
}

}  // namespace Authz

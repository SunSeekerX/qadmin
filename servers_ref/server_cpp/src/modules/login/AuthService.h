// 登录认证服务 — 组合 DB(Drogon DbClient raw SQL) + Redis + JWT + bcrypt
// 职责对齐 NestJS LoginService + AuthService + sys_auth.service.validateToken
// 纯胶水层：SQL/Redis/JWT 调用编排，菜单树构建在 RouterTree（纯函数）

#pragma once

#include <drogon/HttpRequest.h>
#include <json/json.h>

#include <optional>
#include <string>
#include <vector>

#include "common/JwtUtil.h"

// 登录用户行（sys_user 子集）
struct UserRow {
  long userId;
  std::string userName;
  std::string nickName;
  std::string password;
  std::string status;
  std::string delFlag;
  std::optional<long> deptId;
  int tenantId;
  int allowMultiSession;
};

class AuthService {
 public:
  // ===== 登录校验链（对齐 NestJS LocalStrategy.validate）=====
  // 验证码门控（同 IP 失败≥3）→ 校验账号密码 → 成功清零失败计数，失败累加并抛异常
  // 返回校验通过的用户行；任何失败抛 ApiException（errCode 已注册）
  UserRow validateLogin(const drogon::HttpRequestPtr& req, const std::string& username,
                        const std::string& password, const std::string& uuid, const std::string& code,
                        const std::string& lang);

  // ===== 签发令牌（对齐 NestJS issueToken）=====
  // 原子版本号 → 签 JWT → 单/多会话写 session → getInfo 回填权限缓存 → 返回 {token}
  Json::Value issueToken(const drogon::HttpRequestPtr& req, const UserRow& user);

  // ===== 社交登录签发（对齐 NestJS issueTokenForSocial）=====
  // 按 userId 全局加载（忽略租户）→ 复核 del/status（已在 findUserById 过滤）→ 按用户真实租户签发
  Json::Value issueTokenForUserId(const drogon::HttpRequestPtr& req, long userId);

  // ===== getInfo（对齐 NestJS getInfo）=====
  // 加载用户+角色+权限，回填 Redis 缓存，返回 { user, roles, permissions }
  Json::Value getInfo(long userId);

  // ===== getRouters（对齐 NestJS getRouterByUser）=====
  Json::Value getRouters(long userId);

  // ===== logout（对齐 NestJS logout）=====
  void logout(const std::string& token);

  // ===== 验证码是否必需（同 IP 失败≥3）=====
  bool checkCaptchaRequired(const std::string& ip);

 private:
  // 失败计数（对齐 AuthService incrementLoginAttempts / resetLoginAttempts）
  void incrementLoginAttempts(const std::string& ip);
  void resetLoginAttempts(const std::string& ip);

  // 原子版本号初始化（SET NX + GET，首登=1，已存在读回不覆盖）
  int initOrGetVersion(long userId);

  // 加载用户行（findOneByUsername：del_flag='0' status='0' + 租户）
  std::optional<UserRow> findUserByName(const std::string& userName, int tenantId);
  // 按 id 加载（getInfo/getRouters 用，忽略租户：本人资料）
  std::optional<UserRow> findUserById(long userId);

  // 用户角色 roleKey 列表
  std::vector<std::string> loadRoleKeys(long userId);
  // 用户角色 roleId 列表
  std::vector<long> loadRoleIds(long userId);
  // 用户完整角色对象列表（缓存 qadmin:admin:roles 用，对齐 NestJS user.roles 全字段）
  Json::Value loadRoleObjects(long userId);
  // 角色 → 去重权限标识
  std::vector<std::string> permissionsByRoles(const std::vector<long>& roleIds);
  // 部门名
  std::string deptName(long deptId);
};

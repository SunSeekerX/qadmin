// 用户服务 — 行为对齐 NestJS sys_user.service.ts（raw SQL，租户隔离，软删，bcrypt）
// 关联（角色/岗位）用 delete+insert；超管账号 user_id=1 受保护
// list 支持数据权限片段 + 按角色正/反向过滤（角色管理的已分配/未分配列表复用）

#pragma once

#include <drogon/HttpRequest.h>
#include <json/json.h>

#include <optional>
#include <string>
#include <vector>

class UserService {
 public:
  // 分页列表 → {rows,total}；dataScopeSql 空=不加；roleId>0 时按角色过滤(reverse=未分配)
  Json::Value list(const drogon::HttpRequestPtr& req, const std::string& userName, const std::string& phonenumber,
                   const std::string& status, long deptId, const std::string& dataScopeSql, long roleId, bool reverse,
                   long skip, long take);
  // 用户详情（含 dept/posts/roles + postIds/roleIds），one/authRole 用
  Json::Value userAllInfo(const drogon::HttpRequestPtr& req, long userId,
                          const std::string& dataScopeSql = "", bool self = false);
  // 全部角色（下拉用）
  Json::Value listAllRoles(const drogon::HttpRequestPtr& req);

  void addUser(const drogon::HttpRequestPtr& req, const Json::Value& body, const std::string& userName);
  // 批量导入插入（对齐 NestJS insert）：逐行校验必填/查重 + bcrypt，批量写入；不写角色/岗位关联
  void insert(const drogon::HttpRequestPtr& req, const Json::Value& rows, const std::string& userName);
  void updateUser(const drogon::HttpRequestPtr& req, const Json::Value& body, const std::string& userName);
  void remove(const drogon::HttpRequestPtr& req, const std::vector<long>& userIds, const std::string& userName);
  void resetPwd(const drogon::HttpRequestPtr& req, long userId, const std::string& password,
                const std::string& userName);
  // 个人中心：更新自己的信息（仅更新 body 中出现的 biz 字段，对齐 NestJS 部分更新语义）
  void updateProfile(const drogon::HttpRequestPtr& req, const Json::Value& body, long userId);
  // 个人中心：按认证用户 ID 校验旧密码并清理既有会话。
  void updateSelfPwd(const drogon::HttpRequestPtr& req, const std::string& oldPassword, const std::string& newPassword);
  void updateAuthRole(const drogon::HttpRequestPtr& req, long userId, const std::vector<long>& roleIds,
                      const std::string& userName);
  void changeStatus(const drogon::HttpRequestPtr& req, long userId, const std::string& status,
                    const std::string& userName);
  // authRole：返回 {user, roles:[...flag]}
  Json::Value authRole(const drogon::HttpRequestPtr& req, long userId);

 private:
  void assertNotSuperAdminUser(long userId);
  void assertNoSuperAdminRole(const std::vector<long>& roleIds);
  bool existsByUserName(const drogon::HttpRequestPtr& req, const std::string& userName, long excludeUserId);
  std::vector<long> loadRoleIds(long userId);
  std::vector<long> loadPostIds(long userId);
  void writeRolesPosts(long userId, const std::vector<long>& roleIds, const std::vector<long>& postIds);
};

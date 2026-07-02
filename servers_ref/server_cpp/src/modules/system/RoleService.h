// 角色服务 — 行为对齐 NestJS sys_role.service.ts（raw SQL，租户隔离，软删）
// 关联更新用 delete+insert；批量用 IN(...) 一条 SQL；超管角色(role_key='admin'/role_id=1)受保护
// 角色/数据权限/成员变更后失效相关用户登录态（SessionCache）

#pragma once

#include <drogon/HttpRequest.h>
#include <json/json.h>

#include <string>
#include <vector>

class RoleService {
 public:
  void addOrUpdate(const drogon::HttpRequestPtr& req, const Json::Value& body, const std::string& userName);
  // 分页列表 → {rows,total}
  Json::Value list(const drogon::HttpRequestPtr& req, const std::string& roleName, const std::string& roleKey,
                   const std::string& status, long skip, long take);
  Json::Value findById(const drogon::HttpRequestPtr& req, long roleId);
  void remove(const drogon::HttpRequestPtr& req, const std::vector<long>& roleIds, const std::string& userName);
  void updateDataScope(const drogon::HttpRequestPtr& req, const Json::Value& body, const std::string& userName);
  void changeStatus(const drogon::HttpRequestPtr& req, long roleId, const std::string& status,
                    const std::string& userName);
  // 分配/取消用户角色
  void cancel(const drogon::HttpRequestPtr& req, long roleId, const std::vector<long>& userIds);
  void selectAll(const drogon::HttpRequestPtr& req, long roleId, const std::vector<long>& userIds);

 private:
  // 校验角色属于当前租户 + 非超管；不存在/外租户/超管抛异常
  void assertEditable(const drogon::HttpRequestPtr& req, long roleId);
  bool isSuperAdminRole(long roleId);
  std::vector<long> findUserIdsByRoleIds(const std::vector<long>& roleIds);
};

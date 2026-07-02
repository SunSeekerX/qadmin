// 部门服务 — 行为对齐 NestJS sys_dept.service.ts（raw SQL，mpath 物化路径，租户隔离）
// 软删 del_flag='0'/'2'；树构建复用 TreeBuilder

#pragma once

#include <drogon/HttpRequest.h>
#include <json/json.h>

#include <optional>
#include <string>
#include <vector>

class DeptService {
 public:
  void addOrUpdate(const drogon::HttpRequestPtr& req, const Json::Value& body, const std::string& userName);
  Json::Value list(const drogon::HttpRequestPtr& req, const std::string& deptName, const std::string& status);
  Json::Value findRawById(const drogon::HttpRequestPtr& req, long deptId);
  Json::Value outList(const drogon::HttpRequestPtr& req, long deptId);
  // 树（带数据权限片段，treeselectByOrg）
  Json::Value treeselectByOrg(const drogon::HttpRequestPtr& req, const std::string& dataScopeSql);
  // 树（无数据权限，roleDeptTreeselect 用）
  Json::Value treeselect(const drogon::HttpRequestPtr& req);
  std::vector<long> getCheckedKeys(const drogon::HttpRequestPtr& req, long roleId);
  bool hasChildren(const drogon::HttpRequestPtr& req, long parentId);
  void remove(const drogon::HttpRequestPtr& req, long deptId, const std::string& userName);

 private:
  // 返回 {mpath, tenantId}；不存在/不属当前租户返回 nullopt
  struct DeptCore {
    std::string mpath;
    int tenantId;
  };
  std::optional<DeptCore> findCoreById(const drogon::HttpRequestPtr& req, long deptId);
};

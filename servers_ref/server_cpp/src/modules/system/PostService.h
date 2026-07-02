// 岗位服务 — 行为对齐 NestJS sys_post.service.ts（raw SQL，租户隔离）
// 岗位编码唯一（uk_post_code）；删除按租户过滤防跨租户删

#pragma once

#include <drogon/HttpRequest.h>
#include <json/json.h>

#include <string>
#include <vector>

class PostService {
 public:
  void addOrUpdate(const drogon::HttpRequestPtr& req, const Json::Value& body, const std::string& userName);
  Json::Value list(const drogon::HttpRequestPtr& req, const std::string& postCode, const std::string& postName,
                   const std::string& status, long skip, long take);
  Json::Value findById(const drogon::HttpRequestPtr& req, long postId);
  void remove(const drogon::HttpRequestPtr& req, const std::vector<long>& postIds);
  // 岗位编码是否已存在（新增前校验）
  bool existsByPostCode(const drogon::HttpRequestPtr& req, const std::string& postCode);
};

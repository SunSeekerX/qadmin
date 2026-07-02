// 通知公告服务 — 行为对齐 NestJS sys_notice.service.ts（raw SQL，租户隔离）
// 列表不返回 notice_content（大字段），详情返回全量；删除按租户过滤防跨租户删

#pragma once

#include <drogon/HttpRequest.h>
#include <json/json.h>

#include <string>
#include <vector>

class NoticeService {
 public:
  void addOrUpdate(const drogon::HttpRequestPtr& req, const Json::Value& body, const std::string& userName);
  Json::Value list(const drogon::HttpRequestPtr& req, const std::string& noticeTitle, const std::string& createBy,
                   const std::string& noticeType, long skip, long take);
  Json::Value findById(const drogon::HttpRequestPtr& req, long noticeId);
  void remove(const drogon::HttpRequestPtr& req, const std::vector<long>& noticeIds);
};

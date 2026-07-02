// 随言服务 — 行为对齐 NestJS isay.service.ts（raw SQL，全局表无租户隔离）
// biz_isay: content(Markdown text) + status(char(1) 0发布 1隐藏)
// publicList 仅返回 id/content/create_time 且强制 status='0'

#pragma once

#include <json/json.h>

#include <string>
#include <vector>

class IsayService {
 public:
  // 新增（createBy/updateBy = userName）
  void add(const Json::Value& body, const std::string& userName);
  // 更新（仅 content/status，updateBy = userName）
  void update(const Json::Value& body, const std::string& userName);
  // 管理列表：status/keyword 过滤，按 create_time DESC 分页
  Json::Value list(const std::string& status, const std::string& keyword, long skip, long take);
  // 公开列表：强制 status='0'，仅返回 id/content/create_time
  Json::Value publicList(const std::string& keyword, long skip, long take);
  // 详情
  Json::Value findById(long id);
  // 批量删除
  void remove(const std::vector<long>& ids);
};

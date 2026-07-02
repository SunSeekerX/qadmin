// 导航管理服务 — 行为对齐 NestJS nav.service.ts（raw SQL，全局表无租户隔离）
// 分类 biz_nav_category + 网站 biz_nav_website（注意 website 的分类列在 DB 是 camelCase `categoryId`）
// check-url 做 SSRF 字面量黑名单 + 超时 HEAD（对齐 NestJS isBlockedSsrfHost）

#pragma once

#include <json/json.h>

#include <string>
#include <vector>

class NavService {
 public:
  // 前端展示完整导航数据（公开）：分类按 sort 升序，每个分类内 items 按 sort 升序
  Json::Value getFullNavData();

  // 分类
  Json::Value getCategoriesPaging(long skip, long take);
  Json::Value getCategoryById(long id);  // 不存在抛 NOT_FOUND
  Json::Value createCategory(const Json::Value& body, const std::string& userName);
  Json::Value updateCategory(long id, const Json::Value& body, const std::string& userName);
  void deleteCategory(long id);                            // 同时删该分类下所有网站
  void deleteCategoryByIds(const std::vector<long>& ids);  // 批量

  // 网站
  Json::Value getWebsites();
  Json::Value getWebsiteById(long id);  // 不存在抛 NOT_FOUND
  Json::Value getWebsitesByCategory(long categoryId);
  Json::Value getWebsitesByCategoryPaging(long categoryId, long skip, long take);
  Json::Value createWebsite(const Json::Value& body, const std::string& userName);  // 校验分类存在
  Json::Value updateWebsite(long id, const Json::Value& body, const std::string& userName);
  void deleteWebsiteById(long id);
  void deleteWebsiteByIds(const std::vector<long>& ids);

  // 通用
  void updateSort(const std::string& type, long id, long sort);  // type=category|website
  bool checkUrl(const std::string& url);
  std::string getFavicon(const std::string& url);
};

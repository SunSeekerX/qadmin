// 导航管理控制器 — 路由对齐 NestJS @Controller('nav')，前缀 /api-cpp
// /nav/data 公开（无 JwtAuthFilter）；其余需登录。写接口校验 biz:nav:add/edit/remove
// 固定路径在 {id} 通配前声明；categories/:categoryId/websites 嵌套路由单独声明

#pragma once

#include <drogon/HttpController.h>

class NavController : public drogon::HttpController<NavController> {
 public:
  METHOD_LIST_BEGIN
  // 公开：前端展示数据（无鉴权）
  ADD_METHOD_TO(NavController::getNavData, "/api-cpp/nav/data", drogon::Get);
  // 通用工具（需登录）
  ADD_METHOD_TO(NavController::checkUrl, "/api-cpp/nav/check-url", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(NavController::getFavicon, "/api-cpp/nav/favicon", drogon::Get, "JwtAuthFilter");
  // 分类
  ADD_METHOD_TO(NavController::getCategoriesPaging, "/api-cpp/nav/categories", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(NavController::createCategory, "/api-cpp/nav/categories", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(NavController::bulkDeleteCategories, "/api-cpp/nav/categories", drogon::Delete, "JwtAuthFilter");
  // 分类下的网站（嵌套，固定段在 :id 前）
  ADD_METHOD_TO(NavController::getWebsitesByCategoryPaging, "/api-cpp/nav/categories/{categoryId}/websites/paging",
                drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(NavController::getWebsitesByCategory, "/api-cpp/nav/categories/{categoryId}/websites", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(NavController::getCategoryById, "/api-cpp/nav/categories/{id}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(NavController::updateCategory, "/api-cpp/nav/categories/{id}", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(NavController::deleteCategory, "/api-cpp/nav/categories/{id}", drogon::Delete, "JwtAuthFilter");
  // 网站
  ADD_METHOD_TO(NavController::getWebsites, "/api-cpp/nav/websites", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(NavController::createWebsite, "/api-cpp/nav/websites", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(NavController::bulkDeleteWebsites, "/api-cpp/nav/websites", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(NavController::getWebsiteById, "/api-cpp/nav/websites/{id}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(NavController::updateWebsite, "/api-cpp/nav/websites/{id}", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(NavController::deleteWebsite, "/api-cpp/nav/websites/{id}", drogon::Delete, "JwtAuthFilter");
  // 排序（type=categories|websites）
  ADD_METHOD_TO(NavController::updateSort, "/api-cpp/nav/{type}/{id}/sort", drogon::Put, "JwtAuthFilter");
  METHOD_LIST_END

  void getNavData(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getCategoriesPaging(const drogon::HttpRequestPtr& req,
                           std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getCategoryById(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                       std::string id);
  void createCategory(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateCategory(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string id);
  void deleteCategory(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string id);
  void bulkDeleteCategories(const drogon::HttpRequestPtr& req,
                            std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getWebsites(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getWebsiteById(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string id);
  void getWebsitesByCategory(const drogon::HttpRequestPtr& req,
                             std::function<void(const drogon::HttpResponsePtr&)>&& callback, std::string categoryId);
  void getWebsitesByCategoryPaging(const drogon::HttpRequestPtr& req,
                                   std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                                   std::string categoryId);
  void createWebsite(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateWebsite(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string id);
  void deleteWebsite(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string id);
  void bulkDeleteWebsites(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateSort(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string type, std::string id);
  void checkUrl(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getFavicon(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
};

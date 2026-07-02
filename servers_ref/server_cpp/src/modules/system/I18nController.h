// 国际化控制器 — 路由对齐 NestJS @Controller('system/i18n')，前缀 /api-cpp
// 全部公开（无 JWT 守卫）：前端 i18n 拉取语言列表/文案包/单 key 翻译
// 数据源 I18nCatalog（catalogs/t），与 NestJS locales 同源契约

#pragma once

#include <drogon/HttpController.h>

class I18nController : public drogon::HttpController<I18nController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(I18nController::langs, "/api-cpp/system/i18n/langs", drogon::Get);
  ADD_METHOD_TO(I18nController::translate, "/api-cpp/system/i18n/t", drogon::Get);
  ADD_METHOD_TO(I18nController::catalog, "/api-cpp/system/i18n/catalog/{lang}", drogon::Get);
  METHOD_LIST_END

  void langs(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void translate(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void catalog(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
               std::string lang);
};

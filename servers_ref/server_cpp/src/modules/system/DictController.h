// 字典管理控制器 — 路由对齐 NestJS @Controller('system') 下 dict/* 路由，前缀 /api-cpp
// 固定路径(refreshCache/optionselect/type/list/export 等)在 {typeId}/{dictCode} 通配之前声明
// dict/data/type/{dictType}：前端 useDict 全站通用，仅登录可访问不挂细粒度权限（对齐 NestJS）

#pragma once

#include <drogon/HttpController.h>

class DictController : public drogon::HttpController<DictController> {
 public:
  METHOD_LIST_BEGIN
  // 字典类型
  ADD_METHOD_TO(DictController::typeList, "/api-cpp/system/dict/type/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(DictController::refreshCache, "/api-cpp/system/dict/type/refreshCache", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(DictController::optionselect, "/api-cpp/system/dict/type/optionselect", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(DictController::exportType, "/api-cpp/system/dict/type/export", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(DictController::addType, "/api-cpp/system/dict/type", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(DictController::updateType, "/api-cpp/system/dict/type", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(DictController::removeType, "/api-cpp/system/dict/type/{typeIds}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(DictController::oneType, "/api-cpp/system/dict/type/{typeId}", drogon::Get, "JwtAuthFilter");
  // 字典数据
  ADD_METHOD_TO(DictController::dataByType, "/api-cpp/system/dict/data/type/{dictType}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(DictController::dataList, "/api-cpp/system/dict/data/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(DictController::exportData, "/api-cpp/system/dict/data/export", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(DictController::addData, "/api-cpp/system/dict/data", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(DictController::updateData, "/api-cpp/system/dict/data", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(DictController::removeData, "/api-cpp/system/dict/data/{dictCodes}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(DictController::oneData, "/api-cpp/system/dict/data/{dictCode}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void typeList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void refreshCache(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void optionselect(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void exportType(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void addType(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateType(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void removeType(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string typeIds);
  void oneType(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
               std::string typeId);
  void dataByType(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string dictType);
  void dataList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void exportData(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void addData(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateData(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void removeData(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string dictCodes);
  void oneData(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
               std::string dictCode);
};

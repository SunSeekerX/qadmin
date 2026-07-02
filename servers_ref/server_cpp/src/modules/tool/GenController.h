// 代码生成控制器 — 路由对齐 NestJS @Controller('tool/gen')，前缀 /api-cpp
// 静态路由(list/db/list/preview/genCode/synchDb/batchGenCode/importTable) 须在 {tableId} 通配之前声明

#pragma once

#include <drogon/HttpController.h>

class GenController : public drogon::HttpController<GenController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(GenController::list, "/api-cpp/tool/gen/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(GenController::dbList, "/api-cpp/tool/gen/db/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(GenController::preview, "/api-cpp/tool/gen/preview/{tableId}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(GenController::genCode, "/api-cpp/tool/gen/genCode/{tableName}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(GenController::synchDb, "/api-cpp/tool/gen/synchDb/{tableName}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(GenController::batchGenCode, "/api-cpp/tool/gen/batchGenCode", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(GenController::importTable, "/api-cpp/tool/gen/importTable", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(GenController::update, "/api-cpp/tool/gen", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(GenController::remove, "/api-cpp/tool/gen/{tableIds}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(GenController::getInfo, "/api-cpp/tool/gen/{tableId}", drogon::Get, "JwtAuthFilter");
  METHOD_LIST_END

  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void dbList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void preview(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
               std::string tableId);
  void genCode(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
               std::string tableName);
  void synchDb(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
               std::string tableName);
  void batchGenCode(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void importTable(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string tableIds);
  void getInfo(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
               std::string tableId);
};

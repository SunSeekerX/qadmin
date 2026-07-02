// 数据库浏览控制器 — 路由对齐 NestJS @Controller('monitor/database')，前缀 /api-cpp
// 行浏览=全库读（含凭据表），全部锁超管 @RequiresRoles('admin')（Authz::checkRole）
// 表名/列名走 service 内 information_schema 校验防注入

#pragma once

#include <drogon/HttpController.h>

class DatabaseController : public drogon::HttpController<DatabaseController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(DatabaseController::getTables, "/api-cpp/monitor/database/tables", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(DatabaseController::getColumns, "/api-cpp/monitor/database/columns/{tableName}", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(DatabaseController::getIndexes, "/api-cpp/monitor/database/indexes/{tableName}", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(DatabaseController::getData, "/api-cpp/monitor/database/data/{tableName}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(DatabaseController::getCreateSql, "/api-cpp/monitor/database/create-sql/{tableName}", drogon::Get,
                "JwtAuthFilter");
  METHOD_LIST_END

  void getTables(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getColumns(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string tableName);
  void getIndexes(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string tableName);
  void getData(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
               std::string tableName);
  void getCreateSql(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string tableName);
};

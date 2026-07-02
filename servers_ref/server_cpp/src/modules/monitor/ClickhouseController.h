// ClickHouse 管理控制器 — 路由对齐 NestJS @Controller('monitor/clickhouse')，前缀 /api-cpp
// 查询类权限 monitor:clickhouse:list；execute-ddl 权限 monitor:clickhouse:ddl
// CH 弱依赖：service 抛 ApiException(503) 时 Common::fail 按 httpStatus=503 返回，前端降级不阻塞

#pragma once

#include <drogon/HttpController.h>

class ClickhouseController : public drogon::HttpController<ClickhouseController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(ClickhouseController::getTables, "/api-cpp/monitor/clickhouse/tables", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(ClickhouseController::getColumns, "/api-cpp/monitor/clickhouse/columns/{tableName}", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(ClickhouseController::getTableData, "/api-cpp/monitor/clickhouse/data/{tableName}", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(ClickhouseController::getCreateSql, "/api-cpp/monitor/clickhouse/create-sql/{tableName}", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(ClickhouseController::getDdlContent, "/api-cpp/monitor/clickhouse/ddl-content", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(ClickhouseController::getSchemaSnapshot, "/api-cpp/monitor/clickhouse/schema-snapshot", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(ClickhouseController::getSchemaDiff, "/api-cpp/monitor/clickhouse/schema-diff", drogon::Get,
                "JwtAuthFilter");
  ADD_METHOD_TO(ClickhouseController::executeDdl, "/api-cpp/monitor/clickhouse/execute-ddl", drogon::Post,
                "JwtAuthFilter");
  METHOD_LIST_END

  void getTables(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getColumns(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string tableName);
  void getTableData(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string tableName);
  void getCreateSql(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string tableName);
  void getDdlContent(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getSchemaSnapshot(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void getSchemaDiff(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void executeDdl(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
};

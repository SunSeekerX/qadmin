// 文件管理控制器 — 路由对齐 NestJS @Controller('infra/file')，前缀 /api-cpp
// 存储配置 config/* 与 download/list 等具体段须在裸 {ids} 删除路由之前注册
// 上传安全：扩展名白名单（拒 .html/.svg/.js 防 XSS）+ 20MB 上限；密钥打码在 Service

#pragma once

#include <drogon/HttpController.h>

class FileController : public drogon::HttpController<FileController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(FileController::upload, "/api-cpp/infra/file/upload", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(FileController::configList, "/api-cpp/infra/file/config/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(FileController::addConfig, "/api-cpp/infra/file/config", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(FileController::updateConfig, "/api-cpp/infra/file/config", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(FileController::setMaster, "/api-cpp/infra/file/config/{id}/master", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(FileController::deleteConfig, "/api-cpp/infra/file/config/{ids}", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(FileController::download, "/api-cpp/infra/file/download/{id}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(FileController::list, "/api-cpp/infra/file/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(FileController::remove, "/api-cpp/infra/file/{ids}", drogon::Delete, "JwtAuthFilter");
  METHOD_LIST_END

  void upload(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void download(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                std::string id);
  void configList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void addConfig(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateConfig(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void setMaster(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                 std::string id);
  void deleteConfig(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string ids);
  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string ids);
};

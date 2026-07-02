// 通用文件上传控制器 — 路由对齐 NestJS @Controller('common') upload/uploads，前缀 /api-cpp
// 用户态上传走本地落盘（uploadPath，按 日期/UUID 生成 key，返回 /upload 路径），不进 infra file 管理表
// 仅需登录（无权限串，对齐 NestJS）；白名单 + 20MB 上限同 infra/file

#pragma once

#include <drogon/HttpController.h>

class CommonController : public drogon::HttpController<CommonController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(CommonController::upload, "/api-cpp/common/upload", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(CommonController::uploads, "/api-cpp/common/uploads", drogon::Post, "JwtAuthFilter");
  METHOD_LIST_END

  void upload(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void uploads(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
};

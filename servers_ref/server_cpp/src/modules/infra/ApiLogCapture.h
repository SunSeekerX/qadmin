// API 访问日志采集 — 把单次请求落库到 api_access_log（+5xx 时 api_error_log）
// 对齐 NestJS ApiAccessLogInterceptor.record / server_php ApiLogCapture
// 融入既有 advice 链（不重建中间件）：main.cc 用 registerPreHandlingAdvice 打时间戳 +
// registerPostHandlingAdvice 在响应产出后调用 record。热路径 fire-and-forget（ApiLogService 内 execSqlAsync）
// 全过程吞异常（采集绝不能影响请求本身）

#pragma once

#include <drogon/HttpRequest.h>
#include <drogon/HttpResponse.h>
#include <json/json.h>

#include <chrono>
#include <iostream>
#include <regex>
#include <string>

#include "common/Common.h"
#include "common/Env.h"
#include "modules/infra/ApiLogService.h"
#include "common/DbUtil.h"

namespace ApiLogCapture {

constexpr size_t kUrlMax = 255;
constexpr size_t kUaMax = 512;
constexpr size_t kMsgMax = 512;
constexpr size_t kTextMax = 60000;

// 采集开关：API_ACCESS_LOG_ENABLE=false 关闭（默认开启）
inline bool enabled() { return Env::get().apiAccessLogEnable; }

// 字符串截断（按字节，UTF-8 不在多字节中途切——简化版按字节截，列宽足够大不影响）
inline std::string cut(const std::string& s, size_t max) { return s.size() > max ? s.substr(0, max) : s; }

// 字段名命中即脱敏（密码/密钥/令牌/盐/凭据等），对齐 NestJS scrubSensitiveData denylist
inline bool isSensitiveField(const std::string& key) {
  static const std::regex re("pass|pwd|secret|token|apikey|accesskey|secretkey|privatekey|salt|credential|authorization",
                             std::regex::icase);
  return std::regex_search(key, re);
}

// 递归脱敏 JSON：命中 denylist 的字段整值替换为 "***"
inline Json::Value scrub(const Json::Value& v) {
  if (v.isObject()) {
    Json::Value out(Json::objectValue);
    for (const auto& key : v.getMemberNames()) {
      out[key] = isSensitiveField(key) ? Json::Value("***") : scrub(v[key]);
    }
    return out;
  }
  if (v.isArray()) {
    Json::Value out(Json::arrayValue);
    for (const auto& item : v) out.append(scrub(item));
    return out;
  }
  return v;
}

// requestParams = JSON({query, body}) 脱敏后截断（path 参数在 advice 不可枚举，省略；与 NestJS params/query/body 近似）
inline std::string buildParams(const drogon::HttpRequestPtr& req) {
  Json::Value payload(Json::objectValue);
  Json::Value query(Json::objectValue);
  for (const auto& [k, v] : req->getParameters()) query[k] = v;
  payload["query"] = scrub(query);
  auto body = req->getJsonObject();
  if (body) payload["body"] = scrub(*body);
  Json::StreamWriterBuilder builder;
  builder["indentation"] = "";
  return cut(Json::writeString(builder, payload), kTextMax);
}

// 原始请求 URL（含 query string），对齐 NestJS originalUrl
inline std::string originalUrl(const drogon::HttpRequestPtr& req) {
  std::string path = req->getPath();
  std::string qs = req->getQuery();
  return qs.empty() ? path : path + "?" + qs;
}

// 从响应体读 envelope 的 code/msg；非 JSON（导出二进制）兜底 code=200 msg=Ok
inline void envelopeCodeMsg(const drogon::HttpResponsePtr& resp, int& code, std::string& msg) {
  code = 200;
  msg = "Ok";
  auto json = resp->getJsonObject();
  if (json && json->isObject()) {
    if (json->isMember("code") && (*json)["code"].isInt()) code = (*json)["code"].asInt();
    if (json->isMember("msg")) msg = (*json)["msg"].asString();
  }
}

// 记录访问日志（+ HTTP>=500 时错误日志）。在 postHandlingAdvice 调用，start 为请求开始的稳态时钟毫秒
inline void record(const drogon::HttpRequestPtr& req, const drogon::HttpResponsePtr& resp, double startMs) {
  try {
    long userId = 0;
    // JwtAuthFilter 通过则注入 userId；公开端点无此属性
    if (req->attributes()->find("userId")) userId = req->attributes()->get<long>("userId");

    int httpStatus = static_cast<int>(resp->getStatusCode());
    int code = 200;
    std::string msg;
    envelopeCodeMsg(resp, code, msg);

    auto now = std::chrono::steady_clock::now();
    double nowMs = std::chrono::duration<double, std::milli>(now.time_since_epoch()).count();
    long duration = static_cast<long>(nowMs - startMs);
    std::string params = buildParams(req);
    std::string userIp = cut(Common::reqIp(req), 50);
    std::string userAgent = cut(req->getHeader("user-agent"), kUaMax);
    std::string requestUrl = cut(originalUrl(req), kUrlMax);
    std::string createTime = DbUtil::utcNow();

    Json::Value access(Json::objectValue);
    access["userId"] = static_cast<Json::Int64>(userId);
    access["requestMethod"] = req->getMethodString();
    access["requestUrl"] = requestUrl;
    access["requestParams"] = params;
    access["userIp"] = userIp;
    access["userAgent"] = userAgent;
    access["status"] = httpStatus;
    access["resultCode"] = code;
    access["resultMsg"] = cut(msg, kMsgMax);
    access["duration"] = static_cast<Json::Int64>(duration);
    access["createTime"] = createTime;
    ApiLogService::instance().addAccessLog(access);

    // 仅 HTTP>=500（框架级真异常）写错误日志；业务 ApiException 经控制器渲染为 HTTP200/body500，属预期不记
    // 说明：本后端控制器统一 catch 后以信封返回，无法在 advice 中区分业务 500 与未捕获异常，故按 HTTP 状态判定（见 knownGaps）
    if (httpStatus >= 500) {
      Json::Value error(Json::objectValue);
      error["userId"] = static_cast<Json::Int64>(userId);
      error["requestMethod"] = req->getMethodString();
      error["requestUrl"] = requestUrl;
      error["requestParams"] = params;
      error["userIp"] = userIp;
      error["userAgent"] = userAgent;
      error["exceptionName"] = "HttpError";
      error["exceptionMessage"] = cut(msg, kTextMax);
      error["exceptionStackTrace"] = "";
      error["processStatus"] = "0";
      error["createTime"] = createTime;
      ApiLogService::instance().addErrorLog(error);
    }
  } catch (const std::exception& e) {
    // 采集自身异常绝不能冒泡到请求
    std::cerr << "[apiLogCapture] " << e.what() << '\n';
  }
}

}  // namespace ApiLogCapture

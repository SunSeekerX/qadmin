// 通用助手：响应信封、请求语言协商、客户端 IP
// 信封逐字对齐契约：成功 {code:200,msg,data:<返回值>}；失败 {code,msg,errCode?}

#pragma once

#include <drogon/HttpRequest.h>
#include <drogon/HttpResponse.h>
#include <json/json.h>

#include <regex>
#include <string>

#include "common/Env.h"
#include "common/I18nCatalog.h"

namespace Common {

// 从 Accept-Language 协商语言（取首选项的前缀匹配 catalog；简化版，够登录切片用）
inline std::string reqLang(const drogon::HttpRequestPtr& req) {
  const Env& env = Env::get();
  if (!env.i18nForceLang.empty()) return env.i18nForceLang;
  if (!env.i18nEnabled) return env.i18nDefaultLang;
  std::string al = req->getHeader("accept-language");
  if (al.find("zh") != std::string::npos) return "zh-CN";
  if (al.find("en") != std::string::npos) return "en-US";
  return env.i18nDefaultLang;
}

// 客户端真实 IP（优先 X-Forwarded-For 首段，回退 peerAddr）
inline std::string reqIp(const drogon::HttpRequestPtr& req) {
  std::string xff = req->getHeader("x-forwarded-for");
  if (!xff.empty()) {
    auto comma = xff.find(',');
    return comma == std::string::npos ? xff : xff.substr(0, comma);
  }
  return req->getPeerAddr().toIp();
}

// 成功响应：返回值统一包进 data 字段 + code/msg（对齐 NestJS ReponseTransformInterceptor AjaxResult.success(data)）
inline drogon::HttpResponsePtr ok(Json::Value data = Json::objectValue, const std::string& msg = "Ok") {
  Json::Value root(Json::objectValue);
  root["code"] = 200;
  root["msg"] = msg;
  root["data"] = data;
  auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
  resp->setStatusCode(drogon::k200OK);
  return resp;
}

// 失败响应：{code,msg,errCode?}；HTTP 状态按 ApiException.httpStatus（401/500→200，403/400→code）
inline drogon::HttpResponsePtr fail(const ApiException& e) {
  Json::Value root(Json::objectValue);
  root["code"] = e.code;
  root["msg"] = std::string(e.what());
  if (!e.bizCode.empty()) root["errCode"] = e.bizCode;
  auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
  resp->setStatusCode(static_cast<drogon::HttpStatusCode>(e.httpStatus));
  return resp;
}

// 上传体积边界守卫：在 multipart 解析(parser.parse)之前按已收 body 大小早拒，避免解析阶段内存翻倍放大
// 对齐 NestJS FileInterceptor(limits.fileSize)/Swift body:.collect(maxSize)/Ruby guard_upload_size!。超限抛 400，由调用方 catch 渲染
// 注：getBody().size() 是整个 multipart 包体（含 boundary/字段头），略大于文件本体，故放宽 1MB 余量再拒，
//     避免"文件本体正好 20MB、包体略超"的合法上传被误拒；单文件本体精确上限由 handler 内 fileLength()/validateFile 二次卡
// （Drogon 在 handler 前已缓冲整个 body，绝对上限由 main.cc setClientMaxBodySize 在框架层兜底拒绝）
constexpr long kUploadBodyMargin = 1024 * 1024;  // multipart 头/boundary 开销余量
inline void guardUploadSize(const drogon::HttpRequestPtr& req, long maxBytes) {
  if (static_cast<long>(req->getBody().size()) > maxBytes + kUploadBodyMargin)
    throw ApiException("上传文件超过大小限制(20MB)", 400);
}

// 纯函数：模板渲染 {key} → params[key]，缺失或复合类型保留原占位符
inline std::string renderTemplate(const std::string& content, const Json::Value& params) {
  if (!params.isObject()) return content;
  static const std::regex re("\\{(\\w+)\\}");
  std::string out;
  auto begin = std::sregex_iterator(content.begin(), content.end(), re);
  auto end = std::sregex_iterator();
  size_t last = 0;
  for (auto it = begin; it != end; ++it) {
    const std::smatch& m = *it;
    out += content.substr(last, m.position() - last);
    std::string key = m[1].str();
    if (params.isMember(key) && !params[key].isNull()) {
      const Json::Value& v = params[key];
      out += (v.isObject() || v.isArray()) ? m.str() : v.asString();
    } else {
      out += m.str();
    }
    last = m.position() + m.length();
  }
  out += content.substr(last);
  return out;
}

}  // namespace Common

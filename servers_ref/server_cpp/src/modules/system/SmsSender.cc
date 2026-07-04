#include "modules/system/SmsSender.h"

#include "common/NestLog.h"

#include <drogon/HttpClient.h>
#include <drogon/drogon.h>
#include <openssl/hmac.h>
#include <openssl/sha.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

// ===== 签名工具（OpenSSL）=====

std::string toHex(const unsigned char* data, size_t len) {
  static const char* hex = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; ++i) {
    out.push_back(hex[data[i] >> 4]);
    out.push_back(hex[data[i] & 0xF]);
  }
  return out;
}

std::string sha256Hex(const std::string& data) {
  unsigned char digest[SHA256_DIGEST_LENGTH];
  SHA256(reinterpret_cast<const unsigned char*>(data.data()), data.size(), digest);
  return toHex(digest, SHA256_DIGEST_LENGTH);
}

std::vector<unsigned char> hmac256(const std::vector<unsigned char>& key, const std::string& data) {
  unsigned int len = 0;
  unsigned char out[EVP_MAX_MD_SIZE];
  HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()),
       reinterpret_cast<const unsigned char*>(data.data()), data.size(), out, &len);
  return std::vector<unsigned char>(out, out + len);
}

std::vector<unsigned char> hmac256(const std::string& key, const std::string& data) {
  return hmac256(std::vector<unsigned char>(key.begin(), key.end()), data);
}

// 阿里云 RPC 风格 percent 编码（对齐 NestJS percentCode：encodeURIComponent + 替换）
std::string percentCode(const std::string& str) {
  static const std::string unreserved =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.~";
  std::string out;
  for (unsigned char c : str) {
    if (unreserved.find(c) != std::string::npos) {
      out.push_back(static_cast<char>(c));
    } else {
      char buf[4];
      std::snprintf(buf, sizeof(buf), "%%%02X", c);
      out += buf;
    }
  }
  return out;
}

// UTC ISO8601（aliyun x-acs-date：yyyy-MM-ddTHH:mm:ssZ）
std::string utcIso8601() {
  auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
#if defined(_WIN32)
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char buf[24];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
  return buf;
}

// 随机 nonce（aliyun x-acs-signature-nonce）
std::string randomNonce() {
  static const char* hex = "0123456789abcdef";
  std::string s;
  for (int i = 0; i < 32; ++i) s.push_back(hex[std::rand() % 16]);
  return s;
}

// JSON 紧凑序列化（无换行，对齐 JS JSON.stringify 的 key 顺序按插入序）
std::string jsonCompact(const Json::Value& v) {
  Json::StreamWriterBuilder b;
  b["indentation"] = "";
  std::string s = Json::writeString(b, v);
  if (!s.empty() && s.back() == '\n') s.pop_back();
  return s;
}

// 同步发起 HTTP 请求，返回 {status, body}；异常按失败处理
struct HttpResp {
  int status = 0;
  std::string body;
  bool networkOk = false;
};

HttpResp httpRequest(const std::string& url, drogon::HttpMethod method,
                     const std::map<std::string, std::string>& headers, const std::string& body,
                     const std::string& label) {
  HttpResp out;
  try {
    // url 形如 https://host[:port]/path?query；拆出 origin 与 path 供 HttpClient
    std::string scheme, hostPort, pathQuery;
    auto schemeEnd = url.find("://");
    size_t hostStart = 0;
    if (schemeEnd != std::string::npos) {
      scheme = url.substr(0, schemeEnd);
      hostStart = schemeEnd + 3;
    }
    auto pathStart = url.find('/', hostStart);
    if (pathStart == std::string::npos) {
      hostPort = url.substr(hostStart);
      pathQuery = "/";
    } else {
      hostPort = url.substr(hostStart, pathStart - hostStart);
      pathQuery = url.substr(pathStart);
    }
    std::string origin = (scheme.empty() ? "https" : scheme) + "://" + hostPort;
    auto client = drogon::HttpClient::newHttpClient(origin);
    auto req = drogon::HttpRequest::newHttpRequest();
    req->setMethod(method);
    req->setPath(pathQuery);
    for (const auto& kv : headers) req->addHeader(kv.first, kv.second);
    if (!body.empty()) req->setBody(body);
    auto result = client->sendRequest(req, 15.0);
    if (result.first == drogon::ReqResult::Ok && result.second) {
      out.networkOk = true;
      out.status = result.second->getStatusCode();
      out.body = std::string(result.second->getBody());
    } else {
      std::cerr << "[" << label << "] request failed result=" << static_cast<int>(result.first) << '\n';
    }
  } catch (const std::exception& e) {
    std::cerr << "[" << label << "] " << e.what() << '\n';
  }
  return out;
}

Json::Value parseJson(const std::string& body) {
  Json::Value root;
  Json::Reader reader;
  if (!reader.parse(body, root)) return Json::Value(Json::objectValue);
  return root;
}

// ===== 渠道实现 =====

SmsSendResult sendDebug(const SmsChannelRow&, const std::string& mobile, const std::string& content) {
  // 显式 DEBUG 级别（sink 按流会误标成 LOG）：直写统一格式行，级别语义正确
  NestLog::writeLine("DEBUG", "sms", "-> " + mobile + ": " + content, false);
  return {true, ""};
}

SmsSendResult sendHttp(const SmsChannelRow& channel, const std::string& mobile, const std::string& content,
                       const std::string& apiTemplateId, const Json::Value& params) {
  if (channel.apiUrl.empty()) return {false, "http 渠道未配置网关地址"};
  Json::Value payload(Json::objectValue);
  payload["mobile"] = mobile;
  payload["content"] = content;
  payload["signature"] = channel.signature;
  payload["apiKey"] = channel.apiKey;
  payload["apiTemplateId"] = apiTemplateId;
  payload["params"] = params;
  auto resp = httpRequest(channel.apiUrl, drogon::Post, {{"Content-Type", "application/json"}}, jsonCompact(payload),
                          "SMS");
  if (!resp.networkOk || resp.status < 200 || resp.status >= 300)
    return {false, "网关返回 " + std::to_string(resp.status)};
  return {true, ""};
}

// 阿里云短信 Dysmsapi V3（ACS3-HMAC-SHA256）
SmsSendResult sendAliyun(const SmsChannelRow& channel, const std::string& mobile, const std::string& apiTemplateId,
                         const Json::Value& params) {
  static const std::string kHost = "dysmsapi.aliyuncs.com";
  static const std::string kVersion = "2017-05-25";
  if (channel.apiKey.empty() || channel.apiSecret.empty()) return {false, "aliyun 渠道未配置 apiKey/apiSecret"};
  if (channel.signature.empty()) return {false, "aliyun 渠道未配置短信签名"};

  // 1. 业务参数（key 升序）
  std::map<std::string, std::string> query;
  query["PhoneNumbers"] = mobile;
  query["SignName"] = channel.signature;
  query["TemplateCode"] = apiTemplateId;
  query["TemplateParam"] = jsonCompact(params.isObject() ? params : Json::Value(Json::objectValue));
  std::string canonicalQuery;
  for (auto it = query.begin(); it != query.end(); ++it) {
    if (it != query.begin()) canonicalQuery += "&";
    canonicalQuery += percentCode(it->first) + "=" + percentCode(it->second);
  }

  // 2. 空请求体哈希
  std::string hashedPayload = sha256Hex("");

  // 3. 规范化请求头（host + x-acs-*，key 升序）
  std::map<std::string, std::string> headers;
  headers["host"] = kHost;
  headers["x-acs-version"] = kVersion;
  headers["x-acs-action"] = "SendSms";
  headers["x-acs-date"] = utcIso8601();
  headers["x-acs-signature-nonce"] = randomNonce();
  headers["x-acs-content-sha256"] = hashedPayload;
  std::string canonicalHeaders, signedHeaders;
  for (auto it = headers.begin(); it != headers.end(); ++it) {
    canonicalHeaders += it->first + ":" + it->second + "\n";
    if (it != headers.begin()) signedHeaders += ";";
    signedHeaders += it->first;
  }

  // 4. Authorization 签名
  std::string canonicalRequest =
      std::string("POST") + "\n" + "/" + "\n" + canonicalQuery + "\n" + canonicalHeaders + "\n" + signedHeaders +
      "\n" + hashedPayload;
  std::string stringToSign = "ACS3-HMAC-SHA256\n" + sha256Hex(canonicalRequest);
  auto sigBytes = hmac256(channel.apiSecret, stringToSign);
  std::string signature = toHex(sigBytes.data(), sigBytes.size());
  std::string authorization = "ACS3-HMAC-SHA256 Credential=" + channel.apiKey + ", SignedHeaders=" + signedHeaders +
                              ", Signature=" + signature;

  // 5. 发起请求（host 由 client 自动设置，发送其余头 + Authorization）
  std::map<std::string, std::string> reqHeaders;
  for (const auto& kv : headers)
    if (kv.first != "host") reqHeaders[kv.first] = kv.second;
  reqHeaders["Authorization"] = authorization;
  auto resp = httpRequest("https://" + kHost + "/?" + canonicalQuery, drogon::Post, reqHeaders, "", "SMS-ALIYUN");
  Json::Value data = parseJson(resp.body);
  if (data["Code"].asString() == "OK") return {true, ""};
  std::string code = data.isMember("Code") ? data["Code"].asString() : std::to_string(resp.status);
  std::string msg = data.isMember("Message") ? data["Message"].asString() : "阿里云短信发送失败";
  return {false, code + ": " + msg};
}

// 腾讯云短信 v3（TC3-HMAC-SHA256）
SmsSendResult sendTencent(const SmsChannelRow& channel, const std::string& mobile, const std::string& apiTemplateId,
                          const Json::Value& params) {
  static const std::string kHost = "sms.tencentcloudapi.com";
  static const std::string kVersion = "2021-01-11";
  static const std::string kRegion = "ap-guangzhou";
  // apiKey = "secretId sdkAppId"
  std::string trimmed = channel.apiKey;
  std::string secretId, sdkAppId;
  {
    std::istringstream iss(trimmed);
    iss >> secretId >> sdkAppId;
  }
  if (secretId.empty() || sdkAppId.empty()) return {false, "tencent 渠道 apiKey 需配置为 \"secretId sdkAppId\""};
  if (channel.apiSecret.empty()) return {false, "tencent 渠道未配置 apiSecret"};

  // 1. 请求体（TemplateParamSet 按 params 值顺序）
  const std::string action = "SendSms";
  Json::Value body(Json::objectValue);
  Json::Value phoneSet(Json::arrayValue);
  phoneSet.append(mobile);
  body["PhoneNumberSet"] = phoneSet;
  body["SmsSdkAppId"] = sdkAppId;
  body["SignName"] = channel.signature;
  body["TemplateId"] = apiTemplateId;
  Json::Value paramSet(Json::arrayValue);
  if (params.isObject())
    for (const auto& key : params.getMemberNames()) {
      const Json::Value& v = params[key];
      paramSet.append(v.isString() ? v.asString() : jsonCompact(v));
    }
  body["TemplateParamSet"] = paramSet;
  std::string bodyJson = jsonCompact(body);

  // 2. 规范化请求与签名
  auto now = std::chrono::system_clock::now();
  long timestamp = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
  std::time_t tt = static_cast<std::time_t>(timestamp);
  std::tm tm{};
#if defined(_WIN32)
  gmtime_s(&tm, &tt);
#else
  gmtime_r(&tt, &tm);
#endif
  char dateBuf[11];
  std::strftime(dateBuf, sizeof(dateBuf), "%Y-%m-%d", &tm);
  std::string date = dateBuf;

  std::string canonicalHeaders = "content-type:application/json; charset=utf-8\nhost:" + kHost + "\nx-tc-action:" +
                                 "sendsms" + "\n";
  std::string signedHeaders = "content-type;host;x-tc-action";
  std::string canonicalRequest =
      std::string("POST") + "\n" + "/" + "\n" + "" + "\n" + canonicalHeaders + "\n" + signedHeaders + "\n" +
      sha256Hex(bodyJson);
  std::string credentialScope = date + "/sms/tc3_request";
  std::string stringToSign = "TC3-HMAC-SHA256\n" + std::to_string(timestamp) + "\n" + credentialScope + "\n" +
                             sha256Hex(canonicalRequest);

  auto secretDate = hmac256("TC3" + channel.apiSecret, date);
  auto secretService = hmac256(secretDate, "sms");
  auto secretSigning = hmac256(secretService, "tc3_request");
  auto sigBytes = hmac256(secretSigning, stringToSign);
  std::string signature = toHex(sigBytes.data(), sigBytes.size());

  // 3. 发起请求
  std::map<std::string, std::string> headers;
  headers["Content-Type"] = "application/json; charset=utf-8";
  headers["X-TC-Action"] = action;
  headers["X-TC-Timestamp"] = std::to_string(timestamp);
  headers["X-TC-Version"] = kVersion;
  headers["X-TC-Region"] = kRegion;
  headers["Authorization"] = "TC3-HMAC-SHA256 Credential=" + secretId + "/" + credentialScope +
                             ", SignedHeaders=" + signedHeaders + ", Signature=" + signature;
  auto resp = httpRequest("https://" + kHost, drogon::Post, headers, bodyJson, "SMS-TENCENT");
  Json::Value data = parseJson(resp.body);
  Json::Value response = data.isMember("Response") ? data["Response"] : Json::Value(Json::objectValue);
  if (response.isMember("Error"))
    return {false, response["Error"]["Code"].asString() + ": " + response["Error"]["Message"].asString()};
  if (response.isMember("SendStatusSet") && response["SendStatusSet"].isArray() &&
      response["SendStatusSet"].size() > 0) {
    const Json::Value& first = response["SendStatusSet"][0];
    if (first["Code"].asString() == "Ok") return {true, ""};
    return {false, first["Code"].asString() + ": " + first["Message"].asString()};
  }
  return {false, "腾讯云短信发送失败"};
}

}  // namespace

namespace SmsSender {

SmsSendResult send(const SmsChannelRow& channel, const std::string& mobile, const std::string& content,
                   const std::string& apiTemplateId, const Json::Value& params) {
  if (channel.code == "debug") return sendDebug(channel, mobile, content);
  if (channel.code == "http") return sendHttp(channel, mobile, content, apiTemplateId, params);
  if (channel.code == "aliyun") return sendAliyun(channel, mobile, apiTemplateId, params);
  if (channel.code == "tencent") return sendTencent(channel, mobile, apiTemplateId, params);
  return {false, "短信渠道[" + channel.code +
                     "]暂未实现，请使用 debug/http/aliyun/tencent 或扩展 sms_sender"};
}

}  // namespace SmsSender

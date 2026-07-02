// 短信发送器 — 对齐 NestJS sys_sms_sender.ts
// 内置渠道：debug（仅打印）/ http（通用 HTTP 网关）/ aliyun（ACS3-HMAC-SHA256）/ tencent（TC3-HMAC-SHA256）
// 渠道行从 sms_channel 读出；签名用 OpenSSL HMAC-SHA256/SHA256；外部请求走 Drogon HttpClient（统一记录禁裸调）

#pragma once

#include <json/json.h>

#include <string>

// 渠道行（sms_channel 子集，对齐 NestJS SysSmsChannel 发送所需字段）
struct SmsChannelRow {
  std::string signature;
  std::string code;
  std::string apiUrl;
  std::string apiKey;
  std::string apiSecret;
};

struct SmsSendResult {
  bool success = false;
  std::string error;
};

namespace SmsSender {

// 按渠道 code 选择实现并发送；params 为渲染参数对象（aliyun/tencent 透传）
// content 为已渲染文本（http/debug 用）；apiTemplateId 为渠道侧模板 ID（aliyun=TemplateCode，tencent=TemplateId）
SmsSendResult send(const SmsChannelRow& channel, const std::string& mobile, const std::string& content,
                   const std::string& apiTemplateId, const Json::Value& params);

}  // namespace SmsSender

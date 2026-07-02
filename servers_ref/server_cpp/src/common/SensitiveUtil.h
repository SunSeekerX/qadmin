// 数据脱敏 — 对齐 NestJS server/src/common/sensitive.ts
// 敏感列（mail_account.password / sms_channel.api_key·api_secret / social_client.client_secret）
// 出参打码为 "******"（@Sensitive(password)）；编辑提交回传打码值或留空时视为"不修改"保持原值

#pragma once

#include <algorithm>
#include <string>

namespace SensitiveUtil {

// password 类型打码：非空恒返回固定 "******"（对齐 NestJS maskRules[password]）
inline std::string maskPassword(const std::string& value) { return value.empty() ? value : "******"; }

// 出参已打码后，编辑提交可能回传打码值(纯 * 串)或留空：此时视为"不修改"
inline bool isMaskedOrEmpty(const std::string& value) {
  if (value.empty()) return true;
  return std::all_of(value.begin(), value.end(), [](char c) { return c == '*'; });
}

}  // namespace SensitiveUtil

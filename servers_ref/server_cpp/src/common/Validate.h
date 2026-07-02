// 请求体字段校验 — 复刻 NestJS class-validator 的 add/create DTO 规则
// 失败一律抛 ApiException(VALIDATION_FAILED)：HTTP 400 + body{code:400, errCode:VALIDATION_FAILED}
//
// 契约对齐要点（见 tests 契约 + NestJS DTO）：
//   - 全局 ValidationPipe 无 skipMissingProperties：字段带校验装饰器但不带 @IsOptional → 必填
//   - @IsString：值必须是 JSON 字符串（数字/数组/对象/缺失均失败），允许空串（@IsNotEmpty 才拒空）
//   - @IsNumber：值必须是数字。DTO 带 @Type(Number) 的字段接受"数字字符串"(transform)，
//     不带 @Type 的纯 @IsNumber 字段收到字符串则失败。add DTO 里数值字段多为纯 @IsNumber，
//     故数值字段收到非数字（字符串"abc"/数组）判失败
//   - @IsArray：值必须是 JSON 数组
//   - 特殊：@Length(min,max) / @IsUrl / @Matches(hex) / @IsIn(枚举) / @Min/@Max
//
// 用法：控制器 add/create 里先 Validate::xxx，再进 service。body 为空对象/缺字段即抛。

#pragma once

#include <json/json.h>

#include <regex>
#include <string>
#include <vector>

#include "common/I18nCatalog.h"

namespace Validate {

// 抛校验失败（统一 VALIDATION_FAILED）
[[noreturn]] inline void fail(const std::string& lang) { throw I18n::bizError("VALIDATION_FAILED", lang); }

// 请求体必须是 JSON 对象（顶层传数组/标量应校验失败，而非进 service 后 500）。
// 数组等非对象值调 Json::Value::isMember 会抛异常，故所有 req/opt 前先过此关。
inline bool has(const Json::Value& b, const char* key) { return b.isObject() && b.isMember(key); }

// 必填字符串：必须存在且为 JSON 字符串（允许空串，对齐 @IsString 不含 @IsNotEmpty）
inline void reqString(const Json::Value& b, const char* key, const std::string& lang) {
  if (!has(b, key) || !b[key].isString()) fail(lang);
}

// 必填数字：必须存在且为数字类型（纯 @IsNumber，收到字符串/数组判失败）
inline void reqNumber(const Json::Value& b, const char* key, const std::string& lang) {
  if (!has(b, key) || !b[key].isNumeric()) fail(lang);
}

// 必填布尔：@IsBoolean
inline void reqBool(const Json::Value& b, const char* key, const std::string& lang) {
  if (!has(b, key) || !b[key].isBool()) fail(lang);
}

// 必填数组：@IsArray
inline void reqArray(const Json::Value& b, const char* key, const std::string& lang) {
  if (!has(b, key) || !b[key].isArray()) fail(lang);
}

// 必填对象：@IsObject
inline void reqObject(const Json::Value& b, const char* key, const std::string& lang) {
  if (!has(b, key) || !b[key].isObject()) fail(lang);
}

// 可选字符串：若存在则必须为字符串
inline void optString(const Json::Value& b, const char* key, const std::string& lang) {
  if (has(b, key) && !b[key].isNull() && !b[key].isString()) fail(lang);
}

// 可选数字：若存在则必须为数字
inline void optNumber(const Json::Value& b, const char* key, const std::string& lang) {
  if (has(b, key) && !b[key].isNull() && !b[key].isNumeric()) fail(lang);
}

// 可选「数字或可转数字的字符串」（@Type(Number) + @IsNumber）：存在时数字直接过；
// 字符串须能整体解析为数字（"5" 过、"abc" 失败），对齐 class-validator transform 后 IsNumber
inline void optNumericLike(const Json::Value& b, const char* key, const std::string& lang) {
  if (!has(b, key) || b[key].isNull()) return;
  const Json::Value& v = b[key];
  if (v.isNumeric()) return;
  if (v.isString()) {
    const std::string s = v.asString();
    if (s.empty()) fail(lang);
    size_t pos = 0;
    try {
      std::stod(s, &pos);
    } catch (...) {
      fail(lang);
    }
    if (pos != s.size()) fail(lang);  // 尾部有非数字字符（"5abc"）
    return;
  }
  fail(lang);  // 数组/对象/布尔
}

// 必填非空字符串（@IsNotEmpty + @IsString）：存在 + 为字符串 + 去空后非空
inline void reqNonEmptyString(const Json::Value& b, const char* key, const std::string& lang) {
  if (!has(b, key) || !b[key].isString() || b[key].asString().empty()) fail(lang);
}

// 必填整数且在闭区间 [min,max]（@IsInt + @Min + @Max）：拒非数字/小数/越界
inline void reqIntRange(const Json::Value& b, const char* key, long min, long max, const std::string& lang) {
  if (!has(b, key) || !b[key].isNumeric()) fail(lang);
  double d = b[key].asDouble();
  if (d != static_cast<double>(static_cast<long>(d))) fail(lang);  // 含小数（10.5）判失败
  long v = static_cast<long>(d);
  if (v < min || v > max) fail(lang);
}

// 字符串长度约束（@Length(min,max)，按字节计；仅当字段存在且为字符串时检查）
inline void length(const Json::Value& b, const char* key, size_t min, size_t max, const std::string& lang) {
  if (!has(b, key) || !b[key].isString()) return;
  size_t n = b[key].asString().size();
  if (n < min || n > max) fail(lang);
}

// 枚举约束（@IsIn；字段存在且为字符串时其值必须命中）
inline void isIn(const Json::Value& b, const char* key, const std::vector<std::string>& allowed,
                 const std::string& lang) {
  if (!has(b, key) || !b[key].isString()) return;
  const std::string v = b[key].asString();
  for (const auto& a : allowed)
    if (v == a) return;
  fail(lang);
}

// URL 校验（@IsUrl：要求 http/https 协议 + host，对齐 class-validator 默认 require_protocol）
inline void isUrl(const Json::Value& b, const char* key, const std::string& lang) {
  if (!has(b, key) || !b[key].isString()) return;
  static const std::regex re(R"(^https?://[^\s/$.?#].[^\s]*$)", std::regex::icase);
  if (!std::regex_match(b[key].asString(), re)) fail(lang);
}

// hex 颜色（@Matches(/^#[0-9A-Fa-f]{6}$/)）
inline void hexColor(const Json::Value& b, const char* key, const std::string& lang) {
  if (!has(b, key) || !b[key].isString()) return;
  static const std::regex re(R"(^#[0-9A-Fa-f]{6}$)");
  if (!std::regex_match(b[key].asString(), re)) fail(lang);
}

// 正则不匹配即失败（@Matches；字段存在且为字符串时检查）。用于 XSS 防护等
inline void matches(const Json::Value& b, const char* key, const std::regex& re, const std::string& lang) {
  if (!has(b, key) || !b[key].isString()) return;
  if (!std::regex_search(b[key].asString(), re)) fail(lang);
}

// 禁止匹配（@Matches(/^(?!.*<script)/i) 的等价：命中即失败）。用于 postName 防 <script>
inline void forbidPattern(const Json::Value& b, const char* key, const std::regex& re, const std::string& lang) {
  if (!has(b, key) || !b[key].isString()) return;
  if (std::regex_search(b[key].asString(), re)) fail(lang);
}

}  // namespace Validate

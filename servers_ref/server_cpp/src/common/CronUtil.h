// Cron 归一化 + 分钟粒度匹配 — 逐字对齐 NestJS normalizeCron/isDueAt + Go cron_match.go
// Quartz 6/7 段去秒段取标准 5 段，'?'→'*'；匹配按业务时区墙钟（TimeUtil::utcToBizTm）
// dom/dow 都受限时取并集（Vixie cron 语义，对齐 cron-parser）

#pragma once

#include <ctime>
#include <sstream>
#include <string>
#include <vector>

#include "common/TimeUtil.h"

namespace CronUtil {

inline std::vector<std::string> splitFields(const std::string& s) {
  std::vector<std::string> out;
  std::istringstream iss(s);
  std::string tok;
  while (iss >> tok) out.push_back(tok);
  return out;
}

// Quartz 6/7 段去秒段取标准 5 段；'?' 换 '*'
inline std::string normalize(const std::string& expr) {
  auto parts = splitFields(expr);
  std::vector<std::string> five = parts;
  if (parts.size() >= 6) five = std::vector<std::string>(parts.begin() + 1, parts.begin() + 6);
  std::string out;
  for (size_t i = 0; i < five.size(); ++i) {
    if (i) out += " ";
    out += (five[i] == "?" ? "*" : five[i]);
  }
  return out;
}

// 单段范围匹配：支持 a / a-b / */n / a-b/n（与 Go matchRange 逐字一致）
inline bool matchRange(const std::string& part, int value, int min, int max) {
  int step = 1;
  std::string rangePart = part;
  auto slash = part.find('/');
  if (slash != std::string::npos) {
    try {
      step = std::stoi(part.substr(slash + 1));
    } catch (...) {
      return false;
    }
    if (step <= 0) return false;
    rangePart = part.substr(0, slash);
  }
  int lo = min, hi = max;
  if (rangePart == "*") {
    // */n：全域按步长
  } else if (rangePart.find('-') != std::string::npos) {
    auto dash = rangePart.find('-');
    try {
      lo = std::stoi(rangePart.substr(0, dash));
      hi = std::stoi(rangePart.substr(dash + 1));
    } catch (...) {
      return false;
    }
  } else {
    int v = 0;
    try {
      v = std::stoi(rangePart);
    } catch (...) {
      return false;
    }
    // 单值无步长：精确匹配；带步长(如 5/15)：从 v 起按步长到 max
    if (step == 1) return v == value;
    lo = v;
  }
  if (value < lo || value > hi) return false;
  return (value - lo) % step == 0;
}

// 字段匹配：* / 单段 / 逗号列表
inline bool matchField(const std::string& field, int value, int min, int max) {
  if (field == "*") return true;
  std::istringstream iss(field);
  std::string part;
  while (std::getline(iss, part, ','))
    if (matchRange(part, value, min, max)) return true;
  return false;
}

// 周几匹配，7 与 0 都表示周日
inline bool matchDow(const std::string& field, int dow) {
  if (field == "*") return true;
  if (matchField(field, dow, 0, 7)) return true;
  return dow == 0 && matchField(field, 7, 0, 7);
}

// 标准 5 段表达式在给定 UTC 时刻(按业务时区墙钟)是否到点（分钟粒度）
inline bool matchesMinute(const std::string& expr5, std::time_t utc) {
  auto fields = splitFields(expr5);
  if (fields.size() != 5) return false;
  std::tm lt = TimeUtil::utcToBizTm(utc);
  if (!matchField(fields[0], lt.tm_min, 0, 59)) return false;
  if (!matchField(fields[1], lt.tm_hour, 0, 23)) return false;
  if (!matchField(fields[3], lt.tm_mon + 1, 1, 12)) return false;
  const std::string& domField = fields[2];
  const std::string& dowField = fields[4];
  bool domOK = matchField(domField, lt.tm_mday, 1, 31);
  bool dowOK = matchDow(dowField, lt.tm_wday);
  // dom 与 dow 都受限时取并集；否则取交集（Vixie cron 标准）
  if (domField != "*" && dowField != "*") return domOK || dowOK;
  return domOK && dowOK;
}

}  // namespace CronUtil

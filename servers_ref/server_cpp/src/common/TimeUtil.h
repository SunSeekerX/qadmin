// 业务时区转换 — 对齐 NestJS env.ts bizBeginToUtc/bizEndInclusiveToUtc + Go BizBeginToUtc/BizEndExclusiveToUtc
// 进程恒 UTC（main.cc setenv TZ=UTC）；业务时区只在两处体现：cron 日界判定 + 日期范围筛选
// C++17 无 tz 支持，借 OS tzdata（cpp 在 Linux 容器运行）：mutex 保护下临时 setenv(TZ=bizTz)+tzset 做转换，用完还原 UTC
// mktime/localtime_r 走 OS tzdata，DST 正确

#pragma once

#include <cstdio>
#include <ctime>
#include <cstdlib>
#include <mutex>
#include <string>

#include "common/Env.h"

namespace TimeUtil {

inline std::mutex& tzMutex() {
  static std::mutex m;
  return m;
}

// UTC time_t → 指定业务时区墙钟 std::tm（tz 显式传入，不经 Env::get()）。
// 供日志 sink 在 Env 就绪前也能用（避免「Env 构造期打日志 → sink → Env::get()」再入）。
inline std::tm utcToBizTmZone(std::time_t utc, const char* tz) {
  std::lock_guard<std::mutex> lock(tzMutex());
  setenv("TZ", tz, 1);
  tzset();
  std::tm tm{};
  localtime_r(&utc, &tm);
  setenv("TZ", "UTC", 1);
  tzset();
  return tm;
}

// UTC time_t → 业务时区墙钟 std::tm（cron 日界判定用；tz 取 Env）
inline std::tm utcToBizTm(std::time_t utc) {
  return utcToBizTmZone(utc, Env::get().bizTimezone.c_str());
}

// 业务时区墙钟 std::tm → UTC time_t（mktime 按当前 TZ=bizTz 解释，DST 由 tm_isdst=-1 自动判定）
inline std::time_t bizTmToUtc(std::tm bizTm) {
  std::lock_guard<std::mutex> lock(tzMutex());
  setenv("TZ", Env::get().bizTimezone.c_str(), 1);
  tzset();
  bizTm.tm_isdst = -1;
  std::time_t t = mktime(&bizTm);
  setenv("TZ", "UTC", 1);
  tzset();
  return t;
}

// "YYYY-MM-DD HH:mm:ss" 格式化 UTC time_t
inline std::string fmtUtc(std::time_t utc) {
  std::tm tm{};
  gmtime_r(&utc, &tm);
  char buf[20];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
  return buf;
}

// 解析业务时区日期串到 std::tm（接受 'YYYY-MM-DD' 或 'YYYY-MM-DD HH:mm:ss'/'...T...'）；dateOnly=纯日期
inline bool parseBizDate(const std::string& s, std::tm& tm, bool& dateOnly) {
  tm = std::tm{};
  int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;
  std::string t = s;
  // 去首尾空白
  size_t b = t.find_first_not_of(" \t");
  size_t e = t.find_last_not_of(" \t");
  if (b == std::string::npos) return false;
  t = t.substr(b, e - b + 1);
  if (t.size() <= 10) {
    if (std::sscanf(t.c_str(), "%d-%d-%d", &y, &mo, &d) != 3) return false;
    dateOnly = true;
  } else {
    std::string norm = t;
    for (char& c : norm)
      if (c == 'T') c = ' ';
    if (std::sscanf(norm.c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &se) < 5) return false;
    dateOnly = false;
  }
  tm.tm_year = y - 1900;
  tm.tm_mon = mo - 1;
  tm.tm_mday = d;
  tm.tm_hour = h;
  tm.tm_min = mi;
  tm.tm_sec = se;
  return true;
}

// 业务时区「起点」串 → UTC "YYYY-MM-DD HH:mm:ss"（纯日期→当天 00:00:00，datetime→原样）；非法返回空 optional
inline bool bizBeginToUtc(const std::string& s, std::string& out) {
  std::tm tm{};
  bool dateOnly = false;
  if (!parseBizDate(s, tm, dateOnly)) return false;
  out = fmtUtc(bizTmToUtc(tm));
  return true;
}

// 业务时区「闭区间终点」串 → UTC "YYYY-MM-DD HH:mm:ss"（纯日期→当天 23:59:59，datetime→原样）；非法返回 false
inline bool bizEndInclusiveToUtc(const std::string& s, std::string& out) {
  std::tm tm{};
  bool dateOnly = false;
  if (!parseBizDate(s, tm, dateOnly)) return false;
  if (dateOnly) {
    tm.tm_hour = 23;
    tm.tm_min = 59;
    tm.tm_sec = 59;
  }
  out = fmtUtc(bizTmToUtc(tm));
  return true;
}

}  // namespace TimeUtil

// 共享 SQL/请求助手 — raw SQL 拼装的安全基元 + 当前用户上下文读取
// 字符串值一律走 quote() 转义后内联（中和注入）；数字 id 走 stol 校验后 joinIds 内联
// 与 AuthService 既有风格一致：数字内联、字符串经处理，单条 execSqlSync(sql)

#pragma once

#include <drogon/HttpRequest.h>
#include <drogon/drogon.h>

#include <chrono>
#include <ctime>
#include <optional>
#include <string>
#include <vector>

#include "common/Env.h"
#include "common/RedisKeys.h"
#include "common/RedisUtil.h"

namespace DbUtil {

inline drogon::orm::DbClientPtr db() { return drogon::app().getDbClient(); }

// 唯一索引冲突判定（对齐 NestJS catch e.code==='ER_DUP_ENTRY' || e.errno===1062）
// Drogon SqlError 的 what() 透传 MySQL 报文，含 "Duplicate entry" / "1062"
inline bool isDuplicateKey(const std::string& errWhat) {
  return errWhat.find("Duplicate entry") != std::string::npos || errWhat.find("1062") != std::string::npos;
}

// 当前 UTC datetime 字符串（DB 始终存 UTC，对齐 AuthService utcNow）
inline std::string utcNow() {
  auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
#if defined(_WIN32)
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char buf[20];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
  return buf;
}

// MySQL 字符串字面量转义并加单引号（sql_mode 未启 NO_BACKSLASH_ESCAPES，转义 \ 与 ' 即可中和注入）
inline std::string quote(const std::string& s) {
  std::string out = "'";
  for (char c : s) {
    if (c == '\\' || c == '\'') out.push_back('\\');
    out.push_back(c);
  }
  out.push_back('\'');
  return out;
}

// 数字 id 列表拼成 "1,2,3"（调用方保证元素已是校验过的整数，无注入面）
inline std::string joinIds(const std::vector<long>& ids) {
  std::string s;
  for (size_t i = 0; i < ids.size(); ++i) s += (i ? "," : "") + std::to_string(ids[i]);
  return s;
}

// 逗号分隔字符串 → 校验过的 long 数组（非法段跳过；用于 :ids 路径参数）
inline std::vector<long> parseIdList(const std::string& csv) {
  std::vector<long> ids;
  size_t start = 0;
  while (start <= csv.size()) {
    size_t comma = csv.find(',', start);
    std::string seg = csv.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
    if (!seg.empty()) {
      try {
        ids.push_back(std::stol(seg));
      } catch (const std::exception& e) {
        std::cerr << "[parseIdList] " << e.what() << '\n';
      }
    }
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return ids;
}

// 当前登录用户 id（JwtAuthFilter 注入）
inline long currentUserId(const drogon::HttpRequestPtr& req) { return req->attributes()->get<long>("userId"); }

// 当前请求租户号（JwtAuthFilter 注入）
inline int currentTenantId(const drogon::HttpRequestPtr& req) { return req->attributes()->get<int>("tenantId"); }

// 当前用户名（create_by/update_by 用，对齐 NestJS UserInfoPipe 读 Redis adminName 缓存）
inline std::string currentUserName(const drogon::HttpRequestPtr& req) {
  auto name = RedisUtil::get(RedisKeys::adminName(currentUserId(req)));
  return name ? *name : "";
}

// 租户隔离 SQL 片段：tenantEnable 时返回 " AND `alias`.tenant_id = N"，否则空（对齐各后端 TenantContext.SqlAnd）
// 注：sys_menu 非租户表（继承 BaseEntity 无 tenant_id），菜单查询不调用本助手
inline std::string tenantAnd(const std::string& alias, const drogon::HttpRequestPtr& req) {
  if (!Env::get().tenantEnable) return "";
  return " AND " + alias + ".tenant_id = " + std::to_string(currentTenantId(req));
}

// 分页：从 query 取 pageNum(1基)/pageSize → skip/take（对齐 NestJS PaginationPipe）
struct Page {
  long skip = 0;
  long take = 0;
};
inline Page page(const drogon::HttpRequestPtr& req) {
  Page p;
  long pageNum = 0, pageSize = 0;
  try {
    std::string pn = req->getParameter("pageNum");
    std::string ps = req->getParameter("pageSize");
    if (!pn.empty()) pageNum = std::stol(pn);
    if (!ps.empty()) pageSize = std::stol(ps);
  } catch (const std::exception& e) {
    std::cerr << "[page] " << e.what() << '\n';
  }
  p.take = pageSize;
  p.skip = pageNum > 0 ? (pageNum - 1) * pageSize : 0;
  return p;
}

}  // namespace DbUtil

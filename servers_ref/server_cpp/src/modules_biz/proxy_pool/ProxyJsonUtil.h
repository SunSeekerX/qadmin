#pragma once

#include <drogon/orm/Field.h>
#include <json/json.h>

#include <string>

namespace ProxyPool {

// 解析 DB json 列字符串（缺失/非法返回 null）
inline Json::Value parseJsonCol(const drogon::orm::Field& f) {
  if (f.isNull()) return Json::Value(Json::nullValue);
  Json::Value root;
  Json::Reader reader;
  std::string raw = f.as<std::string>();
  if (raw.empty() || !reader.parse(raw, root)) return Json::Value(Json::nullValue);
  return root;
}

}  // namespace ProxyPool

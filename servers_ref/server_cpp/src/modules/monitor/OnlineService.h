// 在线用户服务 — 行为对齐 NestJS mon_online.service.ts + Go online_service.go
// 读 qadmin:admin:online:* (SCAN，禁 KEYS) → AdminOnlineFields JSON，按 ip/name 过滤
// 强退：单 session key(qadmin:admin:online:{userId}:{sid}) 时只踢该会话；从 token/tokens 撤销对应 jwt + 删 online key

#pragma once

#include <json/json.h>

#include <string>

class OnlineService {
 public:
  // 在线用户列表（ip/name 子串过滤）→ {rows,total}
  Json::Value online(const std::string& ipaddr, const std::string& userName);
  // 强退指定 tokenKey（online key 字符串）
  void deletOnline(const std::string& tokenKey);
};

// JWT HS256 签发/校验 — 逐字对齐跨后端契约
// payload: { userId:int, pv:int, sid:string, tenantId:int, sat, idle, iat, exp }
// secret = Env JWT_SECRET（与 NestJS bcryptjs/jsonwebtoken 同密钥才能互验）

#pragma once

#include <jwt-cpp/jwt.h>

#include <chrono>
#include <optional>
#include <string>

#include "common/Env.h"

struct JwtClaims {
  long userId;
  int pv;
  std::string sid;
  int tenantId;
  long idle = 0;
  long exp = 0;
};

namespace JwtUtil {

// 签发：HS256，claims 逐字对齐 NestJS payload + iat/exp（exp = now + tokenPeriod 秒）
inline std::string generate(long userId, int pv, const std::string& sid, int tenantId) {
  const Env& env = Env::get();
  auto now = std::chrono::system_clock::now();
  auto sat = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
  auto exp = now + std::chrono::seconds(env.tokenPeriod);
  // jwt-cpp 默认把数字 claim 存为 picojson double，与 jsonwebtoken/NestJS 的数字 claim 兼容
  return jwt::create()
      .set_payload_claim("userId", jwt::claim(picojson::value(static_cast<double>(userId))))
      .set_payload_claim("pv", jwt::claim(picojson::value(static_cast<double>(pv))))
      .set_payload_claim("sid", jwt::claim(std::string(sid)))
      .set_payload_claim("tenantId", jwt::claim(picojson::value(static_cast<double>(tenantId))))
      .set_payload_claim("sat", jwt::claim(picojson::value(static_cast<double>(sat))))
      .set_payload_claim("idle", jwt::claim(picojson::value(static_cast<double>(env.sessionIdle))))
      .set_issued_at(now)
      .set_expires_at(exp)
      .sign(jwt::algorithm::hs256{env.jwtSecret});
}

// 校验签名 + 过期，解析 claims；失败返回 nullopt（不抛）
inline std::optional<JwtClaims> verify(const std::string& token) {
  const Env& env = Env::get();
  try {
    auto decoded = jwt::decode(token);
    auto verifier = jwt::verify().allow_algorithm(jwt::algorithm::hs256{env.jwtSecret});
    verifier.verify(decoded);  // 校验签名 + exp
    JwtClaims c;
    c.exp = static_cast<long>(decoded.get_payload_claim("exp").as_number());
    if (decoded.has_payload_claim("idle")) c.idle = static_cast<long>(decoded.get_payload_claim("idle").as_number());
    c.userId = static_cast<long>(decoded.get_payload_claim("userId").as_number());
    c.pv = static_cast<int>(decoded.get_payload_claim("pv").as_number());
    if (decoded.has_payload_claim("sid")) c.sid = decoded.get_payload_claim("sid").as_string();
    c.tenantId = static_cast<int>(decoded.get_payload_claim("tenantId").as_number());
    return c;
  } catch (const std::exception& e) {
    std::cerr << "[jwt] verify failed: " << e.what() << '\n';
    return std::nullopt;
  }
}

// 解析但不校验过期（logout 用，取 userId/sid）；签名仍校验
inline std::optional<JwtClaims> parseNoExpiry(const std::string& token) {
  const Env& env = Env::get();
  try {
    auto decoded = jwt::decode(token);
    // 只验签名，不验 exp
    auto verifier = jwt::verify()
                        .allow_algorithm(jwt::algorithm::hs256{env.jwtSecret})
                        .expires_at_leeway(0x7fffffff);
    verifier.verify(decoded);
    JwtClaims c;
    c.userId = static_cast<long>(decoded.get_payload_claim("userId").as_number());
    c.pv = static_cast<int>(decoded.get_payload_claim("pv").as_number());
    if (decoded.has_payload_claim("sid")) c.sid = decoded.get_payload_claim("sid").as_string();
    c.tenantId = static_cast<int>(decoded.get_payload_claim("tenantId").as_number());
    return c;
  } catch (const std::exception& e) {
    std::cerr << "[jwt] parseNoExpiry failed: " << e.what() << '\n';
    return std::nullopt;
  }
}

}  // namespace JwtUtil

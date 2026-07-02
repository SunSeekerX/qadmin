// bcrypt 密码校验 — 与 NestJS bcryptjs 互验（标准 $2a/$2b，round 10）
// 登录只需 compare(明文, hash)；hash 生成留待用户管理模块（本切片不实现）
// 依赖 libbcrypt（Niels Provos crypt_blowfish 实现，C 接口）

#pragma once

#include <string>

// libbcrypt C 接口（vendor: github.com/rg3/libbcrypt 或 trusch/libbcrypt）
extern "C" {
int bcrypt_checkpw(const char* passwd, const char* hash);
int bcrypt_gensalt(int factor, char salt[64]);
int bcrypt_hashpw(const char* passwd, const char* salt, char hash[64]);
}

namespace BcryptUtil {

// 校验明文与 bcrypt hash 是否匹配（对齐 NestJS bcrypt.compareSync）
// bcrypt_checkpw 返回 0 表示匹配
inline bool verify(const std::string& plain, const std::string& hash) {
  if (hash.empty()) return false;
  return bcrypt_checkpw(plain.c_str(), hash.c_str()) == 0;
}

// 生成 bcrypt hash（round 10），用户管理写密码时用；登录切片不调用
inline std::string hashPassword(const std::string& plain) {
  char salt[64];
  char hashed[64];
  if (bcrypt_gensalt(10, salt) != 0) return "";
  if (bcrypt_hashpw(plain.c_str(), salt, hashed) != 0) return "";
  return std::string(hashed);
}

}  // namespace BcryptUtil

// 社交登录服务 — 行为对齐 NestJS sys_social.service.ts
// 客户端配置 CRUD（client_secret 出参打码、编辑保持原值）+ 授权 URL 构造 + OAuth2 换 token/拉用户信息
// + 绑定/解绑/我的绑定；社交登录解析后台用户编号。非租户表，raw SQL，外部请求走 Drogon HttpClient

#pragma once

#include <json/json.h>

#include <optional>
#include <string>
#include <vector>

class SocialService {
 public:
  // 构建授权跳转地址
  std::string buildAuthorizeUrl(const std::string& type, const std::string& redirectUri, const std::string& state);

  // 社交登录：换取社交用户并解析其绑定的后台用户编号，未绑定返回 nullopt
  std::optional<long> resolveLoginUser(const std::string& type, const std::string& code,
                                       const std::string& redirectUri);

  // 绑定第三方账号到当前用户
  void bind(long userId, const std::string& type, const std::string& code, const std::string& redirectUri);
  // 解绑
  void unbind(long userId, const std::string& type);
  // 我的绑定列表
  Json::Value myBinds(long userId);

  // ===== 客户端配置 =====
  void addClient(const Json::Value& body, const std::string& userName);
  void updateClient(const Json::Value& body, const std::string& userName);
  void deleteClient(const std::vector<long>& ids);
  Json::Value clientList(const std::string& name, const std::string& status, long skip, long take);
  Json::Value findClientById(long id);

 private:
  // 授权码换 token 再取用户信息，upsert 社交用户，返回社交用户编号
  long exchangeUser(const std::string& type, const std::string& code, const std::string& redirectUri);
};

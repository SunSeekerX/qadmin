// 邮件服务 — 行为对齐 NestJS sys_mail.service.ts
// 账号/模板/日志 CRUD + 按模板发邮件（落日志）；password 出参打码、编辑保持原值
// 非租户表，raw SQL

#pragma once

#include <json/json.h>

#include <string>
#include <vector>

class MailService {
 public:
  // 按模板编码发邮件，落发送日志，返回结果（success/error）
  Json::Value send(const std::string& to, const std::string& templateCode, const Json::Value& params);

  // ===== 账号 =====
  void addAccount(const Json::Value& body, const std::string& userName);
  void updateAccount(const Json::Value& body, const std::string& userName);
  void deleteAccount(const std::vector<long>& ids);
  Json::Value accountList(const std::string& mail, const std::string& status, long skip, long take);
  Json::Value accountEnabledList();
  Json::Value findAccountById(long id);

  // ===== 模板 =====
  void addTemplate(const Json::Value& body, const std::string& userName);
  void updateTemplate(const Json::Value& body, const std::string& userName);
  void deleteTemplate(const std::vector<long>& ids);
  Json::Value templateList(const std::string& code, const std::string& status, long skip, long take);
  Json::Value findTemplateById(long id);

  // ===== 日志 =====
  Json::Value logList(const std::string& toMail, const std::string& sendStatus, long skip, long take);
};

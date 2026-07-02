// 短信服务 — 行为对齐 NestJS sys_sms.service.ts
// 渠道/模板/日志 CRUD + 按模板发短信（落日志）；api_key/api_secret 出参打码、编辑保持原值
// 非租户表，raw SQL

#pragma once

#include <json/json.h>

#include <string>
#include <vector>

class SmsService {
 public:
  // 按模板编码发短信，落发送日志，返回结果（success/error）
  Json::Value sendSms(const std::string& mobile, const std::string& templateCode, const Json::Value& params);

  // ===== 渠道 =====
  void addChannel(const Json::Value& body, const std::string& userName);
  void updateChannel(const Json::Value& body, const std::string& userName);
  void deleteChannel(const std::vector<long>& ids);
  Json::Value channelList(const std::string& signature, const std::string& status, long skip, long take);
  Json::Value channelEnabledList();
  Json::Value findChannelById(long id);

  // ===== 模板 =====
  void addTemplate(const Json::Value& body, const std::string& userName);
  void updateTemplate(const Json::Value& body, const std::string& userName);
  void deleteTemplate(const std::vector<long>& ids);
  Json::Value templateList(const std::string& code, const std::string& status, long skip, long take);
  Json::Value findTemplateById(long id);

  // ===== 日志 =====
  Json::Value logList(const std::string& mobile, const std::string& sendStatus, long skip, long take);
};

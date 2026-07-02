// 站内信服务 — 行为对齐 NestJS sys_notify.service.ts
// 模板 CRUD + 按模板发消息 + 我的消息（列表/未读数/已读/删除）；非租户表，raw SQL

#pragma once

#include <json/json.h>

#include <string>
#include <vector>

class NotifyService {
 public:
  // ===== 发送（供其他业务调用 / send-test）=====
  // 按模板编码向单个用户发站内信；模板不存在或停用抛异常
  void send(const std::string& code, long userId, const Json::Value& params);

  // ===== 我的消息 =====
  Json::Value myList(long userId, const std::string& readStatus, long skip, long take);
  long unreadCount(long userId);
  void markRead(long userId, const std::vector<long>& ids);
  void markAllRead(long userId);
  void deleteMessage(long userId, const std::vector<long>& ids);

  // ===== 模板管理 =====
  void addTemplate(const Json::Value& body, const std::string& userName);
  void updateTemplate(const Json::Value& body, const std::string& userName);
  void deleteTemplate(const std::vector<long>& ids);
  Json::Value templateList(const std::string& name, const std::string& code, const std::string& status, long skip,
                           long take);
  Json::Value findTemplateById(long id);
};

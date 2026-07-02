// 邮件发送器 — 对齐 NestJS sys_mail_sender.ts 的接口契约
// 已知缺口：Drogon 不含 SMTP 客户端，dev 镜像未装 SMTP 库（NestJS 走 nodemailer / C# 走 System.Net.Mail）
// 当前实现为占位：返回失败结果并记录原因，账号/模板/日志 CRUD 与发送日志落库不受影响
// 落地真实发送需引入 SMTP 库（如 libcurl SMTP 或 vmime）后替换 send 实现

#pragma once

#include <string>

// 邮箱账号行（mail_account 子集，发送所需字段）
struct MailAccountRow {
  std::string mail;
  std::string username;
  std::string password;
  std::string host;
  int port = 465;
  std::string ssl;
};

struct MailSendResult {
  bool success = false;
  std::string error;
};

namespace MailSender {

// 发送邮件（占位实现，见文件头已知缺口）；nickname 为发件人昵称
MailSendResult send(const MailAccountRow& account, const std::string& to, const std::string& subject,
                    const std::string& html, const std::string& nickname);

}  // namespace MailSender

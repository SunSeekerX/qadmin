#include "modules/system/MailSender.h"

#include <iostream>

namespace MailSender {

// 占位实现：见头文件「已知缺口」。返回失败 + 明确原因，调用方据此落 mail_log（send_status=2）
MailSendResult send(const MailAccountRow& account, const std::string& to, const std::string& subject,
                    const std::string& /*html*/, const std::string& /*nickname*/) {
  std::cerr << "[MAIL] SMTP 未实现：host=" << account.host << " to=" << to << " subject=" << subject << '\n';
  return {false, "C++ 后端暂未集成 SMTP 客户端，无法实际发送邮件（账号/模板/日志管理可用）"};
}

}  // namespace MailSender

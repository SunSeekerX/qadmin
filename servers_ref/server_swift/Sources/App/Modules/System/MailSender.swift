import Foundation
import Logging

// 邮件发送器 —— 对齐 NestJS sys_mail_sender.ts 的接口契约。
// 已知缺口：Vapor 不含 SMTP 客户端（NestJS 走 nodemailer / C# 走 System.Net.Mail / cpp 同为占位）。
// 当前实现为占位：返回失败结果并记录原因，账号/模板/日志 CRUD 与发送日志落库不受影响。
// 落地真实发送需引入 SMTP 库后替换 send 实现。
enum MailSender {
    // 发送邮件（占位实现，见文件头已知缺口）；nickname 为发件人昵称
    static func send(account: SysMailAccountVO, to: String, subject: String, html: String, nickname: String) -> SendResult {
        Logger(label: "mail").warning("SMTP 未实现：host=\(account.host) to=\(to) subject=\(subject)")
        return SendResult(success: false, error: "Swift 后端暂未集成 SMTP 客户端，无法实际发送邮件（账号/模板/日志管理可用）")
    }
}

package com.qadmin.modules.system.mail

import jakarta.mail.internet.InternetAddress
import jakarta.mail.internet.MimeMessage
import org.slf4j.LoggerFactory
import org.springframework.mail.javamail.JavaMailSenderImpl
import org.springframework.mail.javamail.MimeMessageHelper
import java.nio.charset.StandardCharsets

// 邮件发送结果（对齐 NestJS MailSendResult）
data class MailSendResult(val success: Boolean, val error: String? = null)

// 按账号动态构造 JavaMailSenderImpl 发送 HTML 邮件（对齐 NestJS mail_sender.ts）。
// 发送失败不抛出，返回 error 供上层落日志。
object MailSender {

    private val log = LoggerFactory.getLogger(javaClass)

    fun send(account: MailAccountEntity, to: String, subject: String, html: String, nickname: String?): MailSendResult {
        try {
            val sender = JavaMailSenderImpl()
            sender.host = account.host
            sender.port = account.port ?: 465
            sender.username = account.username
            sender.password = account.password
            sender.defaultEncoding = StandardCharsets.UTF_8.name()
            val props = sender.javaMailProperties
            props["mail.transport.protocol"] = "smtp"
            props["mail.smtp.auth"] = "true"
            // ssl == '1' 走 SMTPS（隐式 SSL），否则走 STARTTLS
            if (account.ssl == "1") {
                props["mail.smtp.ssl.enable"] = "true"
            } else {
                props["mail.smtp.starttls.enable"] = "true"
            }
            val message: MimeMessage = sender.createMimeMessage()
            val helper = MimeMessageHelper(message, true, StandardCharsets.UTF_8.name())
            // from 用账号发件邮箱；有昵称时设展示名
            if (!nickname.isNullOrBlank()) {
                helper.setFrom(InternetAddress(account.mail, nickname, StandardCharsets.UTF_8.name()))
            } else {
                helper.setFrom(account.mail!!)
            }
            helper.setTo(to)
            helper.setSubject(subject)
            helper.setText(html, true)
            sender.send(message)
            return MailSendResult(true)
        } catch (e: Exception) {
            // 发送失败打印完整堆栈，错误信息回传上层落 mail_log
            log.error("send failed to=$to host=${account.host}", e)
            return MailSendResult(false, e.message ?: e.toString())
        }
    }
}

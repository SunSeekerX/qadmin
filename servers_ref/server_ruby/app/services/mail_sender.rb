require 'net/smtp'
require 'base64'

# 邮件发送器，逐字对齐 NestJS sys_mail_sender.ts（走 nodemailer）。Ruby 用标准库 Net::SMTP
# 返回 {success:, error?:}；transport 内部捕获异常，绝不抛出
module MailSender
  module_function

  # account: AR 行（host/port/ssl/username/password/mail），ssl=='1' 走 SMTPS(隐式 TLS)
  def send_mail(account, to, subject, html, nickname = nil)
    from = nickname && !nickname.empty? ? "#{nickname} <#{account.mail}>" : account.mail
    message = build_message(from: from, to: to, subject: subject, html: html)

    smtp = Net::SMTP.new(account.host, account.port.to_i)
    if account.ssl == '1'
      smtp.enable_tls
    else
      smtp.enable_starttls_auto
    end
    smtp.start('localhost', account.username, account.password, :login) do |s|
      s.send_message(message, account.mail, to)
    end
    { success: true }
  rescue StandardError => e
    warn e.full_message
    { success: false, error: e.message.to_s }
  end

  # 组装 MIME 邮件（UTF-8 编码主题 + HTML 正文）
  def build_message(from:, to:, subject:, html:)
    encoded_subject = "=?UTF-8?B?#{Base64.strict_encode64(subject)}?="
    <<~MAIL
      From: #{from}
      To: #{to}
      Subject: #{encoded_subject}
      MIME-Version: 1.0
      Content-Type: text/html; charset=UTF-8
      Content-Transfer-Encoding: 8bit

      #{html}
    MAIL
  end
end

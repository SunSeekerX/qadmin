package com.qadmin.modules.system.mail;

import java.io.UnsupportedEncodingException;
import java.util.Properties;

import com.qadmin.modules.system.mail.entity.MailAccount;
import jakarta.mail.internet.InternetAddress;
import jakarta.mail.internet.MimeMessage;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.mail.javamail.JavaMailSenderImpl;
import org.springframework.mail.javamail.MimeMessageHelper;

// 邮件发送（对齐 NestJS mail_sender.ts，按账号动态构建 SMTP 连接，HTML 正文）
// 账号是 DB 动态来源，不能用 Spring 自动配置的全局 JavaMailSender，发送时按账号现建
// SMTP 协议非 HTTP，不走 HttpClientUtil；失败走 slf4j 打完整堆栈（禁用 printStackTrace/System.out）
public final class MailSender {

  private static final Logger log = LoggerFactory.getLogger(MailSender.class);

  private MailSender() {}

  // 按账号发 HTML 邮件，失败不抛只回结果（对齐 sendMail 返回 MailSendResult）
  public static MailSendResult sendMail(MailAccount account, String to, String subject, String html, String nickname) {
    try {
      JavaMailSenderImpl sender = new JavaMailSenderImpl();
      sender.setHost(account.getHost());
      sender.setPort(account.getPort());
      sender.setUsername(account.getUsername());
      sender.setPassword(account.getPassword());
      sender.setDefaultEncoding("UTF-8");
      Properties props = sender.getJavaMailProperties();
      props.put("mail.transport.protocol", "smtp");
      props.put("mail.smtp.auth", "true");
      // ssl='1' 走 SSL（对齐 secure: ssl === '1'），否则用 STARTTLS
      if ("1".equals(account.getSsl())) {
        props.put("mail.smtp.ssl.enable", "true");
      } else {
        props.put("mail.smtp.starttls.enable", "true");
      }
      MimeMessage message = sender.createMimeMessage();
      MimeMessageHelper helper = new MimeMessageHelper(message, true, "UTF-8");
      helper.setFrom(buildFrom(account.getMail(), nickname));
      helper.setTo(to);
      helper.setSubject(subject);
      helper.setText(html, true);
      sender.send(message);
      return new MailSendResult(true, null);
    } catch (Exception e) {
      // 发送失败打完整堆栈，不抛（落日志由调用方处理）
      log.error("[MAIL] 发送失败 host={} to={}", account.getHost(), to, e);
      return new MailSendResult(false, String.valueOf(e.getMessage()));
    }
  }

  // 发件人地址：有昵称用 "昵称" <mail>，否则裸 mail（对齐 nickname 拼装）
  private static InternetAddress buildFrom(String mail, String nickname) throws UnsupportedEncodingException, jakarta.mail.internet.AddressException {
    if (nickname != null && !nickname.isEmpty()) return new InternetAddress(mail, nickname, "UTF-8");
    return new InternetAddress(mail);
  }
}

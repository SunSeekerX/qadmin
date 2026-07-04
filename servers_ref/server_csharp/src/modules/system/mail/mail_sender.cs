using System.Net;
using System.Net.Mail;
using QAdmin.Entities;

namespace QAdmin.Modules.System;

// 邮件发送结果（对齐 NestJS MailSendResult）
public sealed class MailSendResult
{
    public bool Success { get; set; }
    public string? Error { get; set; }
}

// 邮件发送，等价芋道 MailSendClient；走 SMTP（host/port/ssl/username/password 取自 mail_account，对齐 NestJS sendMail）
public static class MailSender
{
    public static async Task<MailSendResult> SendAsync(MailAccount account, string to, string subject, string html, string? nickname = null)
    {
        try
        {
            using var message = new MailMessage();
            // from：有昵称用 "昵称 <mail>"，否则裸 mail（对齐 NestJS）
            message.From = string.IsNullOrEmpty(nickname) ? new MailAddress(account.Mail) : new MailAddress(account.Mail, nickname);
            message.To.Add(to);
            message.Subject = subject;
            message.Body = html;
            message.IsBodyHtml = true;

            using var client = new SmtpClient(account.Host, account.Port)
            {
                EnableSsl = account.Ssl == "1",
                Credentials = new NetworkCredential(account.Username, account.Password),
            };
            await client.SendMailAsync(message);
            return new MailSendResult { Success = true };
        }
        catch (Exception e)
        {
            Serilog.Log.ForContext(typeof(MailSender)).Error(e, "邮件发送失败");
            return new MailSendResult { Success = false, Error = e.Message };
        }
    }
}

// 邮件发送，对齐 NestJS mail_sender（走 lettre SMTP）
use lettre::message::header::ContentType;
use lettre::message::Mailbox;
use lettre::transport::smtp::authentication::Credentials;
use lettre::transport::smtp::client::{Tls, TlsParameters};
use lettre::{AsyncSmtpTransport, AsyncTransport, Message, Tokio1Executor};

use crate::entities::mail_account;

pub struct SendResult {
  pub success: bool,
  pub error: Option<String>,
}

pub async fn send_mail(account: &mail_account::Model, to: &str, subject: &str, html: &str, nickname: &str) -> SendResult {
  match try_send(account, to, subject, html, nickname).await {
    Ok(()) => SendResult { success: true, error: None },
    Err(e) => SendResult { success: false, error: Some(e) },
  }
}

async fn try_send(account: &mail_account::Model, to: &str, subject: &str, html: &str, nickname: &str) -> Result<(), String> {
  let from_mbox: Mailbox = if nickname.is_empty() {
    account.mail.parse().map_err(|e| format!("发件地址非法: {e}"))?
  } else {
    format!("{} <{}>", nickname, account.mail).parse().map_err(|e| format!("发件地址非法: {e}"))?
  };
  let to_mbox: Mailbox = to.parse().map_err(|e| format!("收件地址非法: {e}"))?;
  let email = Message::builder()
    .from(from_mbox)
    .to(to_mbox)
    .subject(subject)
    .header(ContentType::TEXT_HTML)
    .body(html.to_string())
    .map_err(|e| format!("构造邮件失败: {e}"))?;

  let creds = Credentials::new(account.username.clone(), account.password.clone());
  let tls_params = TlsParameters::new(account.host.clone()).map_err(|e| format!("TLS 参数失败: {e}"))?;
  // ssl=1 用隐式 TLS（端口 465 常见）；否则明文 + 尽力 STARTTLS
  let builder = AsyncSmtpTransport::<Tokio1Executor>::builder_dangerous(&account.host)
    .port(account.port as u16)
    .credentials(creds);
  let mailer = if account.ssl == "1" {
    builder.tls(Tls::Wrapper(tls_params)).build()
  } else {
    builder.tls(Tls::Opportunistic(tls_params)).build()
  };
  mailer.send(email).await.map_err(|e| e.to_string())?;
  Ok(())
}

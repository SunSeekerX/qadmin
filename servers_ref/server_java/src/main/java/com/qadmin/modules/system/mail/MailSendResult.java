package com.qadmin.modules.system.mail;

// 邮件发送结果（对齐 NestJS mail_sender.ts MailSendResult）
public class MailSendResult {

  private boolean success;
  private String error;

  public MailSendResult(boolean success, String error) {
    this.success = success;
    this.error = error;
  }

  public boolean isSuccess() { return success; }
  public void setSuccess(boolean v) { this.success = v; }

  public String getError() { return error; }
  public void setError(String v) { this.error = v; }
}

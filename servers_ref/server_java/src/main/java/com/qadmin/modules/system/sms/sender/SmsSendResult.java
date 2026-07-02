package com.qadmin.modules.system.sms.sender;

// 短信发送结果（对齐 NestJS SmsSendResult）
public class SmsSendResult {

  private final boolean success;
  private final String error;

  private SmsSendResult(boolean success, String error) {
    this.success = success;
    this.error = error;
  }

  public static SmsSendResult ok() {
    return new SmsSendResult(true, null);
  }

  public static SmsSendResult fail(String error) {
    return new SmsSendResult(false, error);
  }

  public boolean isSuccess() { return success; }

  public String getError() { return error; }
}

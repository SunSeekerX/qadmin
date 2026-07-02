package com.qadmin.common;

// 业务异常，语义对齐 NestJS types.ts ApiException(msg, errCode, bizCode)：
// - new ApiException(msg)               → HTTP 200, body code=500, bizCode=null（业务失败默认；msg 为已渲染人话）
// - new ApiException(msg, 401)          → HTTP 200, body code=401（会话/权限一律 401），bizCode=null
// - new ApiException(msg, code)         → HTTP=code, body code=code（其它），bizCode=null
// - new ApiException(msg, code, bizCode)→ 同上 status 规则 + 携带对外语义码 bizCode
// msg 一律当作「已渲染好的人话」（业务异常由 BizErrors.bizError 在抛出时用 t() 按当前 locale 渲染）。
// bizCode = 对外语义错误码（语言无关，序列化到信封 errCode 字段，客户端可 key off 它），统一注册见 modules/system/i18n/BizErrors.java。
// 前端按 body.code 判定（code!=200 即失败）。
public class ApiException extends RuntimeException {

  private final int httpStatus;
  private final int errCode;
  // 对外语义码（null=无语义码，不填信封 errCode 字段）
  private final String bizCode;

  public ApiException(String msg) {
    super(msg);
    this.httpStatus = 200;
    this.errCode = 500;
    this.bizCode = null;
  }

  public ApiException(String msg, int errCode) {
    this(msg, errCode, null);
  }

  public ApiException(String msg, int errCode, String bizCode) {
    super(msg);
    if (errCode == 401) {
      this.httpStatus = 200;
      this.errCode = 401;
    } else if (errCode == 500) {
      this.httpStatus = 200;
      this.errCode = 500;
    } else {
      this.httpStatus = errCode;
      this.errCode = errCode;
    }
    this.bizCode = bizCode;
  }

  public int getHttpStatus() { return httpStatus; }

  public int getErrCode() { return errCode; }

  // 对外语义码，null 表示无语义码（不填信封 errCode 字段）
  public String getBizCode() { return bizCode; }
}

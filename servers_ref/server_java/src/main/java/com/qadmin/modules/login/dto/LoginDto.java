package com.qadmin.modules.login.dto;

import jakarta.validation.constraints.NotBlank;

// 登录相关 DTO 集中文件（对齐 NestJS login/dto）
public class LoginDto {

  private LoginDto() {}

  // 登录入参（对齐 ReqLoginDto）。验证码 code/uuid 仅在需要验证码时校验
  public static class ReqLogin {
    @NotBlank
    private String username;
    @NotBlank
    private String password;
    private String code;
    private String uuid;

    public String getUsername() { return username; }
    public void setUsername(String v) { this.username = v; }

    public String getPassword() { return password; }
    public void setPassword(String v) { this.password = v; }

    public String getCode() { return code; }
    public void setCode(String v) { this.code = v; }

    public String getUuid() { return uuid; }
    public void setUuid(String v) { this.uuid = v; }
  }

  // 验证码图片返回（对齐 ResImageCaptchaDto）：captchaEnabled=false 时不出图（仅该字段）；true 时带 img(base64)+uuid
  @com.fasterxml.jackson.annotation.JsonInclude(com.fasterxml.jackson.annotation.JsonInclude.Include.NON_NULL)
  public static class ResImageCaptcha {
    private final boolean captchaEnabled;
    private final String img;
    private final String uuid;

    // 不需要验证码：仅返回 {captchaEnabled:false}
    public static ResImageCaptcha disabled() {
      return new ResImageCaptcha(false, null, null);
    }

    // 需要验证码：返回 {captchaEnabled:true, img, uuid}
    public static ResImageCaptcha of(String img, String uuid) {
      return new ResImageCaptcha(true, img, uuid);
    }

    private ResImageCaptcha(boolean captchaEnabled, String img, String uuid) {
      this.captchaEnabled = captchaEnabled;
      this.img = img;
      this.uuid = uuid;
    }

    public boolean isCaptchaEnabled() { return captchaEnabled; }
    public String getImg() { return img; }
    public String getUuid() { return uuid; }
  }
}

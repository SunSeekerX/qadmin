package com.qadmin.modules.system.social.dto;

import com.qadmin.common.PageQuery;

// 社交登录模块 DTO 集中文件（对齐 NestJS social.dto.ts）
public class SocialDto {

  private SocialDto() {}

  // 新增/编辑客户端（对齐 ReqAddSocialClientDto/ReqUpdateSocialClientDto，编辑时带 id）
  public static class ReqSaveClient {
    private Integer id;
    private String name;
    private String type;
    private String clientId;
    private String clientSecret;
    private String authorizeUrl;
    private String tokenUrl;
    private String userInfoUrl;
    private String scope;
    private String openidField;
    private String nicknameField;
    private String avatarField;
    private String status;
    private String remark;

    public Integer getId() { return id; }
    public void setId(Integer v) { this.id = v; }

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getType() { return type; }
    public void setType(String v) { this.type = v; }

    public String getClientId() { return clientId; }
    public void setClientId(String v) { this.clientId = v; }

    public String getClientSecret() { return clientSecret; }
    public void setClientSecret(String v) { this.clientSecret = v; }

    public String getAuthorizeUrl() { return authorizeUrl; }
    public void setAuthorizeUrl(String v) { this.authorizeUrl = v; }

    public String getTokenUrl() { return tokenUrl; }
    public void setTokenUrl(String v) { this.tokenUrl = v; }

    public String getUserInfoUrl() { return userInfoUrl; }
    public void setUserInfoUrl(String v) { this.userInfoUrl = v; }

    public String getScope() { return scope; }
    public void setScope(String v) { this.scope = v; }

    public String getOpenidField() { return openidField; }
    public void setOpenidField(String v) { this.openidField = v; }

    public String getNicknameField() { return nicknameField; }
    public void setNicknameField(String v) { this.nicknameField = v; }

    public String getAvatarField() { return avatarField; }
    public void setAvatarField(String v) { this.avatarField = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 分页查询客户端（对齐 ReqSocialClientListDto，name 模糊、status 精确）
  public static class ReqClientList extends PageQuery {
    private String name;
    private String status;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // 社交登录（对齐 ReqSocialLoginDto，type 平台类型 + code 授权码 + redirectUri 回调地址）
  public static class ReqSocialLogin {
    private String type;
    private String code;
    private String redirectUri;

    public String getType() { return type; }
    public void setType(String v) { this.type = v; }

    public String getCode() { return code; }
    public void setCode(String v) { this.code = v; }

    public String getRedirectUri() { return redirectUri; }
    public void setRedirectUri(String v) { this.redirectUri = v; }
  }

  // 绑定第三方账号（对齐 ReqSocialBindDto，字段同登录）
  public static class ReqSocialBind {
    private String type;
    private String code;
    private String redirectUri;

    public String getType() { return type; }
    public void setType(String v) { this.type = v; }

    public String getCode() { return code; }
    public void setCode(String v) { this.code = v; }

    public String getRedirectUri() { return redirectUri; }
    public void setRedirectUri(String v) { this.redirectUri = v; }
  }
}

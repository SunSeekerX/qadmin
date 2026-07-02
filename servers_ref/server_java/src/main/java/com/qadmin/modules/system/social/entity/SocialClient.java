package com.qadmin.modules.system.social.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.fasterxml.jackson.annotation.JsonIgnore;
import com.qadmin.common.BaseEntity;

// 社交登录客户端配置（对齐 NestJS social_client.entity.ts，旧表名 social_client，主键列 id，物理删）
// 通用 OAuth2：openidField/nicknameField/avatarField 可配以适配各平台
@TableName("social_client")
public class SocialClient extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  // 名称
  @TableField("name")
  private String name;

  // 平台类型（github/gitee/dingtalk/wechat/custom 等）
  @TableField("type")
  private String type;

  @TableField("client_id")
  private String clientId;

  // OAuth clientSecret，序列化时隐藏（防查询接口明文回吐凭据）
  @TableField("client_secret")
  @JsonIgnore
  private String clientSecret;

  // 授权地址
  @TableField("authorize_url")
  private String authorizeUrl;

  // 令牌地址
  @TableField("token_url")
  private String tokenUrl;

  // 用户信息地址
  @TableField("user_info_url")
  private String userInfoUrl;

  // 授权范围
  @TableField("scope")
  private String scope;

  // 用户信息里 openid 的字段名（如 id/openid/unionid）
  @TableField("openid_field")
  private String openidField;

  // 用户信息里昵称的字段名
  @TableField("nickname_field")
  private String nicknameField;

  // 用户信息里头像的字段名
  @TableField("avatar_field")
  private String avatarField;

  // 状态（0正常 1停用）
  @TableField("status")
  private String status;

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
}

package com.qadmin.modules.system.social.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 社交用户（第三方账号，对齐 NestJS social_user.entity.ts，旧表名 social_user，主键列 id，物理删）
@TableName("social_user")
public class SocialUser extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  // 平台类型
  @TableField("client_type")
  private String clientType;

  // 第三方唯一标识
  @TableField("openid")
  private String openid;

  // 昵称
  @TableField("nickname")
  private String nickname;

  // 头像
  @TableField("avatar")
  private String avatar;

  // 原始用户信息 JSON
  @TableField("raw_info")
  private String rawInfo;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public String getClientType() { return clientType; }
  public void setClientType(String v) { this.clientType = v; }

  public String getOpenid() { return openid; }
  public void setOpenid(String v) { this.openid = v; }

  public String getNickname() { return nickname; }
  public void setNickname(String v) { this.nickname = v; }

  public String getAvatar() { return avatar; }
  public void setAvatar(String v) { this.avatar = v; }

  public String getRawInfo() { return rawInfo; }
  public void setRawInfo(String v) { this.rawInfo = v; }
}

package com.qadmin.modules.system.social.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 社交账号与后台用户绑定关系（对齐 NestJS social_user_bind.entity.ts，程序关联，旧表名 social_user_bind，主键列 id，物理删）
@TableName("social_user_bind")
public class SocialUserBind extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  // 后台用户编号
  @TableField("user_id")
  private Integer userId;

  // 平台类型
  @TableField("client_type")
  private String clientType;

  // 社交用户编号
  @TableField("social_user_id")
  private Integer socialUserId;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public Integer getUserId() { return userId; }
  public void setUserId(Integer v) { this.userId = v; }

  public String getClientType() { return clientType; }
  public void setClientType(String v) { this.clientType = v; }

  public Integer getSocialUserId() { return socialUserId; }
  public void setSocialUserId(Integer v) { this.socialUserId = v; }
}

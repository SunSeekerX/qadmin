package com.qadmin.modules.system.mail.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 邮件模板实体（对齐 NestJS mail_template.entity.ts，旧表名 mail_template，物理删，程序关联 account_id）
@TableName("mail_template")
public class MailTemplate extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  // 模板编码
  @TableField("code")
  private String code;

  @TableField("name")
  private String name;

  // 发件人昵称
  @TableField("nickname")
  private String nickname;

  // 邮件主题（支持 {param}）
  @TableField("title")
  private String title;

  // 邮件正文 HTML（支持 {param}）
  @TableField("content")
  private String content;

  // 所属账号编号
  @TableField("account_id")
  private Integer accountId;

  // 状态（0正常 1停用）
  @TableField("status")
  private String status;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public String getCode() { return code; }
  public void setCode(String v) { this.code = v; }

  public String getName() { return name; }
  public void setName(String v) { this.name = v; }

  public String getNickname() { return nickname; }
  public void setNickname(String v) { this.nickname = v; }

  public String getTitle() { return title; }
  public void setTitle(String v) { this.title = v; }

  public String getContent() { return content; }
  public void setContent(String v) { this.content = v; }

  public Integer getAccountId() { return accountId; }
  public void setAccountId(Integer v) { this.accountId = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }
}

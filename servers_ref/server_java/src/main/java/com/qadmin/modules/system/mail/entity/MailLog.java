package com.qadmin.modules.system.mail.entity;

import java.time.LocalDateTime;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;

// 邮件发送日志实体（对齐 NestJS mail_log.entity.ts，日志表按约定不继承 BaseEntity，物理删）
@TableName("mail_log")
public class MailLog {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  @TableField("account_id")
  private Integer accountId;

  @TableField("template_id")
  private Integer templateId;

  @TableField("template_code")
  private String templateCode;

  @TableField("to_mail")
  private String toMail;

  @TableField("title")
  private String title;

  @TableField("content")
  private String content;

  // 发送状态（0待发 1成功 2失败）
  @TableField("send_status")
  private String sendStatus;

  // 失败原因
  @TableField("error_msg")
  private String errorMsg;

  @TableField("create_time")
  private LocalDateTime createTime;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public Integer getAccountId() { return accountId; }
  public void setAccountId(Integer v) { this.accountId = v; }

  public Integer getTemplateId() { return templateId; }
  public void setTemplateId(Integer v) { this.templateId = v; }

  public String getTemplateCode() { return templateCode; }
  public void setTemplateCode(String v) { this.templateCode = v; }

  public String getToMail() { return toMail; }
  public void setToMail(String v) { this.toMail = v; }

  public String getTitle() { return title; }
  public void setTitle(String v) { this.title = v; }

  public String getContent() { return content; }
  public void setContent(String v) { this.content = v; }

  public String getSendStatus() { return sendStatus; }
  public void setSendStatus(String v) { this.sendStatus = v; }

  public String getErrorMsg() { return errorMsg; }
  public void setErrorMsg(String v) { this.errorMsg = v; }

  public LocalDateTime getCreateTime() { return createTime; }
  public void setCreateTime(LocalDateTime v) { this.createTime = v; }
}

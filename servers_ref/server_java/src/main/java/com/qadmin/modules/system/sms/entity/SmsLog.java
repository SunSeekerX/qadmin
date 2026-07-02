package com.qadmin.modules.system.sms.entity;

import java.time.LocalDateTime;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;

// 短信发送日志（日志表，按约定不继承 BaseEntity，对齐 NestJS sms_log.entity.ts，物理删）
// createTime 由代码显式 set（INSERT 时 new），不走审计填充
@TableName("sms_log")
public class SmsLog {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  // 渠道编号
  @TableField("channel_id")
  private Integer channelId;

  // 模板编号
  @TableField("template_id")
  private Integer templateId;

  // 模板编码
  @TableField("template_code")
  private String templateCode;

  // 手机号
  @TableField("mobile")
  private String mobile;

  // 渲染后内容
  @TableField("content")
  private String content;

  // 参数 JSON
  @TableField("params")
  private String params;

  // 发送状态（0待发 1成功 2失败）
  @TableField("send_status")
  private String sendStatus;

  // 失败原因
  @TableField("error_msg")
  private String errorMsg;

  // 创建时间
  @TableField("create_time")
  private LocalDateTime createTime;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public Integer getChannelId() { return channelId; }
  public void setChannelId(Integer v) { this.channelId = v; }

  public Integer getTemplateId() { return templateId; }
  public void setTemplateId(Integer v) { this.templateId = v; }

  public String getTemplateCode() { return templateCode; }
  public void setTemplateCode(String v) { this.templateCode = v; }

  public String getMobile() { return mobile; }
  public void setMobile(String v) { this.mobile = v; }

  public String getContent() { return content; }
  public void setContent(String v) { this.content = v; }

  public String getParams() { return params; }
  public void setParams(String v) { this.params = v; }

  public String getSendStatus() { return sendStatus; }
  public void setSendStatus(String v) { this.sendStatus = v; }

  public String getErrorMsg() { return errorMsg; }
  public void setErrorMsg(String v) { this.errorMsg = v; }

  public LocalDateTime getCreateTime() { return createTime; }
  public void setCreateTime(LocalDateTime v) { this.createTime = v; }
}

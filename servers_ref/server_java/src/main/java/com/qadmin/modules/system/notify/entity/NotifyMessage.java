package com.qadmin.modules.system.notify.entity;

import java.time.LocalDateTime;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 站内信消息实体（对齐 NestJS notify_message.entity.ts，按 userId 归属，程序关联）
// 旧表名 notify_message，无 tenant_id 列 → 继承 BaseEntity，物理删，无软删列
// 驼峰列名 userId/templateId/templateCode/... 须 @TableField 显式指定下划线列名
@TableName("notify_message")
public class NotifyMessage extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  // 接收用户编号
  @TableField("user_id")
  private Integer userId;

  // 模板编号
  @TableField("template_id")
  private Integer templateId;

  // 模板编码
  @TableField("template_code")
  private String templateCode;

  // 发送人昵称
  @TableField("template_nickname")
  private String templateNickname;

  // 渲染后内容
  @TableField("template_content")
  private String templateContent;

  // 分类
  @TableField("template_type")
  private String templateType;

  // 是否已读（0未读 1已读）
  @TableField("read_status")
  private String readStatus;

  // 阅读时间
  @TableField("read_time")
  private LocalDateTime readTime;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public Integer getUserId() { return userId; }
  public void setUserId(Integer v) { this.userId = v; }

  public Integer getTemplateId() { return templateId; }
  public void setTemplateId(Integer v) { this.templateId = v; }

  public String getTemplateCode() { return templateCode; }
  public void setTemplateCode(String v) { this.templateCode = v; }

  public String getTemplateNickname() { return templateNickname; }
  public void setTemplateNickname(String v) { this.templateNickname = v; }

  public String getTemplateContent() { return templateContent; }
  public void setTemplateContent(String v) { this.templateContent = v; }

  public String getTemplateType() { return templateType; }
  public void setTemplateType(String v) { this.templateType = v; }

  public String getReadStatus() { return readStatus; }
  public void setReadStatus(String v) { this.readStatus = v; }

  public LocalDateTime getReadTime() { return readTime; }
  public void setReadTime(LocalDateTime v) { this.readTime = v; }
}

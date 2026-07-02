package com.qadmin.modules.system.sms.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 短信模板实体（对齐 NestJS sms_template.entity.ts，程序关联 channel_id，物理删）
@TableName("sms_template")
public class SmsTemplate extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  // 模板编码（业务发送时按此查找）
  @TableField("code")
  private String code;

  // 模板名
  @TableField("name")
  private String name;

  // 模板内容（支持 {param} 占位）
  @TableField("content")
  private String content;

  // 渠道侧模板ID
  @TableField("api_template_id")
  private String apiTemplateId;

  // 所属渠道编号
  @TableField("channel_id")
  private Integer channelId;

  // 状态（0正常 1停用）
  @TableField("status")
  private String status;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public String getCode() { return code; }
  public void setCode(String v) { this.code = v; }

  public String getName() { return name; }
  public void setName(String v) { this.name = v; }

  public String getContent() { return content; }
  public void setContent(String v) { this.content = v; }

  public String getApiTemplateId() { return apiTemplateId; }
  public void setApiTemplateId(String v) { this.apiTemplateId = v; }

  public Integer getChannelId() { return channelId; }
  public void setChannelId(Integer v) { this.channelId = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }
}

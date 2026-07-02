package com.qadmin.modules.system.notify.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 站内信模板实体（对齐 NestJS notify_template.entity.ts，等价芋道 system_notify_template）
// 旧表名 notify_template，无 tenant_id 列 → 继承 BaseEntity，物理删，无软删列
@TableName("notify_template")
public class NotifyTemplate extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  // 模板名
  @TableField("name")
  private String name;

  // 模板编码（发送时按此查找）
  @TableField("code")
  private String code;

  // 发送人昵称
  @TableField("nickname")
  private String nickname;

  // 模板内容（支持 {key} 占位）
  @TableField("content")
  private String content;

  // 分类（system 系统通知 / notice 公告 等）
  @TableField("type")
  private String type;

  // 状态（0正常 1停用）
  @TableField("status")
  private String status;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public String getName() { return name; }
  public void setName(String v) { this.name = v; }

  public String getCode() { return code; }
  public void setCode(String v) { this.code = v; }

  public String getNickname() { return nickname; }
  public void setNickname(String v) { this.nickname = v; }

  public String getContent() { return content; }
  public void setContent(String v) { this.content = v; }

  public String getType() { return type; }
  public void setType(String v) { this.type = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }
}

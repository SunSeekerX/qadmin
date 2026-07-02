package com.qadmin.modules.system.notice.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.TenantBaseEntity;

// 通知公告实体（对齐 NestJS notice.entity.ts，表名 sys_notice，物理删，无软删列）
// init.sql sys_notice 含 tenant_id 列 → 继承 TenantBaseEntity，租户隔离由 TenantLine 插件横切
@TableName("sys_notice")
public class Notice extends TenantBaseEntity {

  @TableId(value = "notice_id", type = IdType.AUTO)
  private Integer noticeId;

  @TableField("notice_title")
  private String noticeTitle;

  @TableField("notice_type")
  private String noticeType;

  @TableField("notice_content")
  private String noticeContent;

  @TableField("status")
  private String status;

  public Integer getNoticeId() { return noticeId; }
  public void setNoticeId(Integer v) { this.noticeId = v; }

  public String getNoticeTitle() { return noticeTitle; }
  public void setNoticeTitle(String v) { this.noticeTitle = v; }

  public String getNoticeType() { return noticeType; }
  public void setNoticeType(String v) { this.noticeType = v; }

  public String getNoticeContent() { return noticeContent; }
  public void setNoticeContent(String v) { this.noticeContent = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }
}

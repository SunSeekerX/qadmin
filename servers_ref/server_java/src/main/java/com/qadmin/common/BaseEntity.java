package com.qadmin.common;

import java.time.LocalDateTime;

import com.baomidou.mybatisplus.annotation.FieldFill;
import com.baomidou.mybatisplus.annotation.TableField;

// 公共列基类（对齐 NestJS common/base_entity.ts）
// create_time/update_time/create_by/update_by 由 MetaObjectHandler 自动填充（代码显式控制时间）
// 无 version 列：NestJS base_entity 已移除乐观锁 version（人工决策 2026-06-21），init.sql 无此列
public class BaseEntity {

  @TableField(value = "create_time", fill = FieldFill.INSERT)
  private LocalDateTime createTime;

  @TableField(value = "update_time", fill = FieldFill.INSERT_UPDATE)
  private LocalDateTime updateTime;

  @TableField(value = "create_by", fill = FieldFill.INSERT)
  private String createBy;

  @TableField(value = "update_by", fill = FieldFill.INSERT_UPDATE)
  private String updateBy;

  @TableField("remark")
  private String remark;

  public LocalDateTime getCreateTime() { return createTime; }
  public void setCreateTime(LocalDateTime v) { this.createTime = v; }

  public LocalDateTime getUpdateTime() { return updateTime; }
  public void setUpdateTime(LocalDateTime v) { this.updateTime = v; }

  public String getCreateBy() { return createBy; }
  public void setCreateBy(String v) { this.createBy = v; }

  public String getUpdateBy() { return updateBy; }
  public void setUpdateBy(String v) { this.updateBy = v; }

  public String getRemark() { return remark; }
  public void setRemark(String v) { this.remark = v; }
}

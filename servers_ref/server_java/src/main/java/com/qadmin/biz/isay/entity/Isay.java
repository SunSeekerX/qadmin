package com.qadmin.biz.isay.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 随言（微语）实体（对齐 NestJS biz/isay isay.entities.ts BizIsay，表 biz_isay，主键列 id，物理删，无软删/version/tenant 列）
// 沿用 nav 写法：直接继承 BaseEntity，version 字段表里没有，version 始终为 null 不参与乐观锁与 INSERT
@TableName("biz_isay")
public class Isay extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  // 内容(Markdown)
  @TableField("content")
  private String content;

  // 状态（0发布 1隐藏）
  @TableField("status")
  private String status;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public String getContent() { return content; }
  public void setContent(String v) { this.content = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }
}

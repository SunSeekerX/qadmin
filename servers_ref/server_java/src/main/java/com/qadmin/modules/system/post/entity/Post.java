package com.qadmin.modules.system.post.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.TenantBaseEntity;

// 岗位实体（对齐 NestJS post.entity.ts，表名 sys_post，物理删，无软删列）
@TableName("sys_post")
public class Post extends TenantBaseEntity {

  @TableId(value = "post_id", type = IdType.AUTO)
  private Integer postId;

  @TableField("post_code")
  private String postCode;

  @TableField("post_name")
  private String postName;

  @TableField("post_sort")
  private Integer postSort;

  @TableField("status")
  private String status;

  public Integer getPostId() { return postId; }
  public void setPostId(Integer v) { this.postId = v; }

  public String getPostCode() { return postCode; }
  public void setPostCode(String v) { this.postCode = v; }

  public String getPostName() { return postName; }
  public void setPostName(String v) { this.postName = v; }

  public Integer getPostSort() { return postSort; }
  public void setPostSort(Integer v) { this.postSort = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }
}

package com.qadmin.modules.system.dept.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableLogic;
import com.baomidou.mybatisplus.annotation.TableName;
import com.fasterxml.jackson.annotation.JsonIgnore;
import com.qadmin.common.TenantBaseEntity;

// 部门实体（对齐 NestJS dept.entity.ts，表名 sys_dept，软删 del_flag 0/2，materialized-path 用 mpath 列）
@TableName("sys_dept")
public class Dept extends TenantBaseEntity {

  @TableId(value = "dept_id", type = IdType.AUTO)
  private Integer deptId;

  @TableField("dept_name")
  private String deptName;

  @TableField("order_num")
  private Integer orderNum;

  @TableField("leader")
  private String leader;

  @TableField("phone")
  private String phone;

  @TableField("email")
  private String email;

  @TableField("status")
  private String status;

  @JsonIgnore
  @TableLogic(value = "0", delval = "2")
  @TableField("del_flag")
  private String delFlag;

  @TableField("mpath")
  private String mpath;

  // 父部门 id（init.sql 列名 parent_dept_id，必须显式）
  @TableField("parent_dept_id")
  private Integer parentId;

  public Integer getDeptId() { return deptId; }
  public void setDeptId(Integer v) { this.deptId = v; }

  public String getDeptName() { return deptName; }
  public void setDeptName(String v) { this.deptName = v; }

  public Integer getOrderNum() { return orderNum; }
  public void setOrderNum(Integer v) { this.orderNum = v; }

  public String getLeader() { return leader; }
  public void setLeader(String v) { this.leader = v; }

  public String getPhone() { return phone; }
  public void setPhone(String v) { this.phone = v; }

  public String getEmail() { return email; }
  public void setEmail(String v) { this.email = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }

  public String getDelFlag() { return delFlag; }
  public void setDelFlag(String v) { this.delFlag = v; }

  public String getMpath() { return mpath; }
  public void setMpath(String v) { this.mpath = v; }

  public Integer getParentId() { return parentId; }
  public void setParentId(Integer v) { this.parentId = v; }
}

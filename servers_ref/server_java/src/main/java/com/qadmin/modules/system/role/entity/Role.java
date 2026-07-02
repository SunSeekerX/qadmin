package com.qadmin.modules.system.role.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableLogic;
import com.baomidou.mybatisplus.annotation.TableName;
import com.fasterxml.jackson.annotation.JsonIgnore;
import com.qadmin.common.TenantBaseEntity;

// 角色实体（对齐 NestJS role.entity.ts，表名 sys_role，软删 del_flag 0/2）
@TableName("sys_role")
public class Role extends TenantBaseEntity {

  @TableId(value = "role_id", type = IdType.AUTO)
  private Integer roleId;

  @TableField("role_name")
  private String roleName;

  @TableField("role_key")
  private String roleKey;

  @TableField("role_sort")
  private Integer roleSort;

  @TableField("data_scope")
  private String dataScope;

  @TableField("menu_check_strictly")
  private Boolean menuCheckStrictly;

  @TableField("dept_check_strictly")
  private Boolean deptCheckStrictly;

  @TableField("status")
  private String status;

  @JsonIgnore
  @TableLogic(value = "0", delval = "2")
  @TableField("del_flag")
  private String delFlag;

  // 非 DB 列：编辑时携带的菜单/部门 id 集合（程序化写中间表）
  @TableField(exist = false)
  private java.util.List<Integer> menuIds;

  @TableField(exist = false)
  private java.util.List<Integer> deptIds;

  // authRole 用：标记用户是否已分配此角色
  @TableField(exist = false)
  private Boolean flag;

  public Integer getRoleId() { return roleId; }
  public void setRoleId(Integer v) { this.roleId = v; }

  public String getRoleName() { return roleName; }
  public void setRoleName(String v) { this.roleName = v; }

  public String getRoleKey() { return roleKey; }
  public void setRoleKey(String v) { this.roleKey = v; }

  public Integer getRoleSort() { return roleSort; }
  public void setRoleSort(Integer v) { this.roleSort = v; }

  public String getDataScope() { return dataScope; }
  public void setDataScope(String v) { this.dataScope = v; }

  public Boolean getMenuCheckStrictly() { return menuCheckStrictly; }
  public void setMenuCheckStrictly(Boolean v) { this.menuCheckStrictly = v; }

  public Boolean getDeptCheckStrictly() { return deptCheckStrictly; }
  public void setDeptCheckStrictly(Boolean v) { this.deptCheckStrictly = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }

  public String getDelFlag() { return delFlag; }
  public void setDelFlag(String v) { this.delFlag = v; }

  public java.util.List<Integer> getMenuIds() { return menuIds; }
  public void setMenuIds(java.util.List<Integer> v) { this.menuIds = v; }

  public java.util.List<Integer> getDeptIds() { return deptIds; }
  public void setDeptIds(java.util.List<Integer> v) { this.deptIds = v; }

  public Boolean getFlag() { return flag; }
  public void setFlag(Boolean v) { this.flag = v; }
}

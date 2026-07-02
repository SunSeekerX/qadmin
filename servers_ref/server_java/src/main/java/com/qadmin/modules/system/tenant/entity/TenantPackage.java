package com.qadmin.modules.system.tenant.entity;

import java.util.List;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableLogic;
import com.baomidou.mybatisplus.annotation.TableName;
import com.baomidou.mybatisplus.extension.handlers.JacksonTypeHandler;
import com.fasterxml.jackson.annotation.JsonIgnore;
import com.qadmin.common.BaseEntity;

// 租户套餐实体（对齐 NestJS tenant_package.entity.ts，表名 sys_tenant_package）
// 套餐决定该租户管理员能分配哪些菜单权限；menu_ids 为 json 列，用 JacksonTypeHandler 映射 List<Integer>
// 自身不隔离；软删 del_flag 0/2
@TableName(value = "sys_tenant_package", autoResultMap = true)
public class TenantPackage extends BaseEntity {

  @TableId(value = "package_id", type = IdType.AUTO)
  private Integer packageId;

  @TableField("name")
  private String name;

  @TableField("status")
  private String status;

  // 关联菜单编号数组（json 列）
  @TableField(value = "menu_ids", typeHandler = JacksonTypeHandler.class)
  private List<Integer> menuIds;

  @JsonIgnore
  @TableLogic(value = "0", delval = "2")
  @TableField("del_flag")
  private String delFlag;

  public Integer getPackageId() { return packageId; }
  public void setPackageId(Integer v) { this.packageId = v; }

  public String getName() { return name; }
  public void setName(String v) { this.name = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }

  public List<Integer> getMenuIds() { return menuIds; }
  public void setMenuIds(List<Integer> v) { this.menuIds = v; }

  public String getDelFlag() { return delFlag; }
  public void setDelFlag(String v) { this.delFlag = v; }
}

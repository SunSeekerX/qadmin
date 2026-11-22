package com.qadmin.biz.proxy.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.TenantBaseEntity;

// 代理-分组关联实体（对齐 NestJS ProxyGroupRel，表 biz_proxy_group_rel，物理删，程序关联无外键）
@TableName("biz_proxy_group_rel")
public class ProxyGroupRel extends TenantBaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  @TableField("proxy_id")
  private Integer proxyId;

  @TableField("group_id")
  private Integer groupId;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public Integer getProxyId() { return proxyId; }
  public void setProxyId(Integer v) { this.proxyId = v; }

  public Integer getGroupId() { return groupId; }
  public void setGroupId(Integer v) { this.groupId = v; }
}

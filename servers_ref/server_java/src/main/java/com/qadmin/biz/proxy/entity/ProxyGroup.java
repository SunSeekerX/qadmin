package com.qadmin.biz.proxy.entity;

import java.util.Map;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.baomidou.mybatisplus.extension.handlers.JacksonTypeHandler;
import com.qadmin.common.TenantBaseEntity;

// 代理分组实体（对齐 NestJS ProxyGroup，表 biz_proxy_group，物理删）
@TableName(value = "biz_proxy_group", autoResultMap = true)
public class ProxyGroup extends TenantBaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  @TableField("name")
  private String name;

  @TableField("description")
  private String description;

  // 状态 (1=启用 0=禁用)
  @TableField("status")
  private Integer status;

  @TableField("sort")
  private Integer sort;

  // 传输层配置 per-group override（json）
  @TableField(value = "transport_config", typeHandler = JacksonTypeHandler.class)
  private Map<String, Object> transportConfig;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public String getName() { return name; }
  public void setName(String v) { this.name = v; }

  public String getDescription() { return description; }
  public void setDescription(String v) { this.description = v; }

  public Integer getStatus() { return status; }
  public void setStatus(Integer v) { this.status = v; }

  public Integer getSort() { return sort; }
  public void setSort(Integer v) { this.sort = v; }

  public Map<String, Object> getTransportConfig() { return transportConfig; }
  public void setTransportConfig(Map<String, Object> v) { this.transportConfig = v; }
}

package com.qadmin.biz.proxy.entity;

import java.util.Map;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.baomidou.mybatisplus.extension.handlers.JacksonTypeHandler;
import com.qadmin.common.TenantBaseEntity;

// 代理池模块配置实体（对齐 NestJS ProxyConfig，表 biz_proxy_config，config_key 唯一）
@TableName(value = "biz_proxy_config", autoResultMap = true)
public class ProxyConfig extends TenantBaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  @TableField("config_key")
  private String configKey;

  @TableField("config_value")
  private String configValue;

  @TableField("description")
  private String description;

  // JSON 配置
  @TableField(value = "config_json", typeHandler = JacksonTypeHandler.class)
  private Map<String, Object> configJson;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public String getConfigKey() { return configKey; }
  public void setConfigKey(String v) { this.configKey = v; }

  public String getConfigValue() { return configValue; }
  public void setConfigValue(String v) { this.configValue = v; }

  public String getDescription() { return description; }
  public void setDescription(String v) { this.description = v; }

  public Map<String, Object> getConfigJson() { return configJson; }
  public void setConfigJson(Map<String, Object> v) { this.configJson = v; }
}

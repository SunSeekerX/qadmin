package com.qadmin.biz.proxy.entity;

import java.time.LocalDateTime;
import java.util.Map;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.baomidou.mybatisplus.extension.handlers.JacksonTypeHandler;
import com.qadmin.common.TenantBaseEntity;

// 代理池实体（对齐 NestJS proxy.entities.ts ProxyPool，表 biz_proxy，物理删）
// transport_config 为 json 列，用 JacksonTypeHandler 映射 Map；autoResultMap 让 typeHandler 查询时生效
@TableName(value = "biz_proxy", autoResultMap = true)
public class ProxyPool extends TenantBaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  @TableField("name")
  private String name;

  @TableField("url")
  private String url;

  // 状态 (1=启用 2=禁用 3=故障)
  @TableField("status")
  private Integer status;

  // 健康状态 (1=健康 0=不健康)
  @TableField("is_healthy")
  private Integer isHealthy;

  @TableField("last_health_check")
  private LocalDateTime lastHealthCheck;

  @TableField("health_check_failures")
  private Integer healthCheckFailures;

  @TableField("total_requests")
  private Long totalRequests;

  @TableField("success_requests")
  private Long successRequests;

  @TableField("avg_latency_ms")
  private Integer avgLatencyMs;

  @TableField("base_weight")
  private Integer baseWeight;

  // 代理等级 (1=金牌 2=银牌 3=铜牌)
  @TableField("tier")
  private Integer tier;

  @TableField("soft_concurrency_limit")
  private Integer softConcurrencyLimit;

  @TableField("hard_concurrency_limit")
  private Integer hardConcurrencyLimit;

  @TableField("last_capacity_probe")
  private LocalDateTime lastCapacityProbe;

  // 传输层配置 per-proxy override（json）
  @TableField(value = "transport_config", typeHandler = JacksonTypeHandler.class)
  private Map<String, Object> transportConfig;

  // 代理到期时间（空=永不过期）
  @TableField("expires_at")
  private LocalDateTime expiresAt;

  // 到期回退模式 none/direct/proxy
  @TableField("fallback_mode")
  private String fallbackMode;

  @TableField("backup_proxy_id")
  private Integer backupProxyId;

  @TableField("expiry_warn_days")
  private Integer expiryWarnDays;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public String getName() { return name; }
  public void setName(String v) { this.name = v; }

  public String getUrl() { return url; }
  public void setUrl(String v) { this.url = v; }

  public Integer getStatus() { return status; }
  public void setStatus(Integer v) { this.status = v; }

  public Integer getIsHealthy() { return isHealthy; }
  public void setIsHealthy(Integer v) { this.isHealthy = v; }

  public LocalDateTime getLastHealthCheck() { return lastHealthCheck; }
  public void setLastHealthCheck(LocalDateTime v) { this.lastHealthCheck = v; }

  public Integer getHealthCheckFailures() { return healthCheckFailures; }
  public void setHealthCheckFailures(Integer v) { this.healthCheckFailures = v; }

  public Long getTotalRequests() { return totalRequests; }
  public void setTotalRequests(Long v) { this.totalRequests = v; }

  public Long getSuccessRequests() { return successRequests; }
  public void setSuccessRequests(Long v) { this.successRequests = v; }

  public Integer getAvgLatencyMs() { return avgLatencyMs; }
  public void setAvgLatencyMs(Integer v) { this.avgLatencyMs = v; }

  public Integer getBaseWeight() { return baseWeight; }
  public void setBaseWeight(Integer v) { this.baseWeight = v; }

  public Integer getTier() { return tier; }
  public void setTier(Integer v) { this.tier = v; }

  public Integer getSoftConcurrencyLimit() { return softConcurrencyLimit; }
  public void setSoftConcurrencyLimit(Integer v) { this.softConcurrencyLimit = v; }

  public Integer getHardConcurrencyLimit() { return hardConcurrencyLimit; }
  public void setHardConcurrencyLimit(Integer v) { this.hardConcurrencyLimit = v; }

  public LocalDateTime getLastCapacityProbe() { return lastCapacityProbe; }
  public void setLastCapacityProbe(LocalDateTime v) { this.lastCapacityProbe = v; }

  public Map<String, Object> getTransportConfig() { return transportConfig; }
  public void setTransportConfig(Map<String, Object> v) { this.transportConfig = v; }

  public LocalDateTime getExpiresAt() { return expiresAt; }
  public void setExpiresAt(LocalDateTime v) { this.expiresAt = v; }

  public String getFallbackMode() { return fallbackMode; }
  public void setFallbackMode(String v) { this.fallbackMode = v; }

  public Integer getBackupProxyId() { return backupProxyId; }
  public void setBackupProxyId(Integer v) { this.backupProxyId = v; }

  public Integer getExpiryWarnDays() { return expiryWarnDays; }
  public void setExpiryWarnDays(Integer v) { this.expiryWarnDays = v; }
}

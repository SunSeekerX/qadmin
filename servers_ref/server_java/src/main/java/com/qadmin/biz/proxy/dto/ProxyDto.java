package com.qadmin.biz.proxy.dto;

import java.util.List;
import java.util.Map;

import jakarta.validation.constraints.NotBlank;

// 代理池 DTO 集中文件（对齐 NestJS proxy.dto.ts）。控制器写接口用 @RequestBody 绑定，查询用 @ModelAttribute
public class ProxyDto {

  private ProxyDto() {}

  // ========== 代理 CRUD ==========

  // 创建代理（对齐 CreateProxyDto）
  public static class CreateProxy {
    @NotBlank(message = "代理名称不能为空")
    private String name;
    @NotBlank(message = "代理地址不能为空")
    private String url;
    private String remark;
    private Integer baseWeight;
    private Integer tier;
    private Map<String, Object> transportConfig;
    // 业务时区时间字符串(YYYY-MM-DD HH:mm:ss)，service 转 UTC；空串=清除到期
    private String expiresAt;
    private String fallbackMode;
    private Integer backupProxyId;
    private Integer expiryWarnDays;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }
    public String getUrl() { return url; }
    public void setUrl(String v) { this.url = v; }
    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
    public Integer getBaseWeight() { return baseWeight; }
    public void setBaseWeight(Integer v) { this.baseWeight = v; }
    public Integer getTier() { return tier; }
    public void setTier(Integer v) { this.tier = v; }
    public Map<String, Object> getTransportConfig() { return transportConfig; }
    public void setTransportConfig(Map<String, Object> v) { this.transportConfig = v; }
    public String getExpiresAt() { return expiresAt; }
    public void setExpiresAt(String v) { this.expiresAt = v; }
    public String getFallbackMode() { return fallbackMode; }
    public void setFallbackMode(String v) { this.fallbackMode = v; }
    public Integer getBackupProxyId() { return backupProxyId; }
    public void setBackupProxyId(Integer v) { this.backupProxyId = v; }
    public Integer getExpiryWarnDays() { return expiryWarnDays; }
    public void setExpiryWarnDays(Integer v) { this.expiryWarnDays = v; }
  }

  // 批量创建项（对齐 { items: [{ name, url }] }）
  public static class BatchCreateItem {
    private String name;
    private String url;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }
    public String getUrl() { return url; }
    public void setUrl(String v) { this.url = v; }
  }

  public static class BatchCreate {
    private List<BatchCreateItem> items;

    public List<BatchCreateItem> getItems() { return items; }
    public void setItems(List<BatchCreateItem> v) { this.items = v; }
  }

  // ========== 分组 ==========

  public static class CreateProxyGroup {
    @NotBlank(message = "分组名称不能为空")
    private String name;
    private String description;
    private Integer status;
    private Integer sort;
    private Map<String, Object> transportConfig;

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

  // 设置代理分组 body { groupIds: [] }
  public static class SetGroups {
    private List<Integer> groupIds;

    public List<Integer> getGroupIds() { return groupIds; }
    public void setGroupIds(List<Integer> v) { this.groupIds = v; }
  }

  // 批量获取代理分组 body { proxyIds: [] }
  public static class ProxyIds {
    private List<Integer> proxyIds;

    public List<Integer> getProxyIds() { return proxyIds; }
    public void setProxyIds(List<Integer> v) { this.proxyIds = v; }
  }

  // ========== 健康检查配置（partial merge，省略字段保留旧值）==========

  public static class UpdateHealthCheckConfig {
    private Boolean cronEnabled;

    public Boolean getCronEnabled() { return cronEnabled; }
    public void setCronEnabled(Boolean v) { this.cronEnabled = v; }
  }

  // ========== TLS 指纹配置 ==========

  public static class CreateTlsProfile {
    @NotBlank(message = "配置名称不能为空")
    private String name;
    private String description;
    private String ciphers;
    private String ecdhCurve;
    private String sigalgs;
    private List<String> alpnProtocols;
    private String minVersion;
    private String maxVersion;
    private Integer status;
    private Integer sort;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }
    public String getDescription() { return description; }
    public void setDescription(String v) { this.description = v; }
    public String getCiphers() { return ciphers; }
    public void setCiphers(String v) { this.ciphers = v; }
    public String getEcdhCurve() { return ecdhCurve; }
    public void setEcdhCurve(String v) { this.ecdhCurve = v; }
    public String getSigalgs() { return sigalgs; }
    public void setSigalgs(String v) { this.sigalgs = v; }
    public List<String> getAlpnProtocols() { return alpnProtocols; }
    public void setAlpnProtocols(List<String> v) { this.alpnProtocols = v; }
    public String getMinVersion() { return minVersion; }
    public void setMinVersion(String v) { this.minVersion = v; }
    public String getMaxVersion() { return maxVersion; }
    public void setMaxVersion(String v) { this.maxVersion = v; }
    public Integer getStatus() { return status; }
    public void setStatus(Integer v) { this.status = v; }
    public Integer getSort() { return sort; }
    public void setSort(Integer v) { this.sort = v; }
  }

  // 测试 TLS 指纹配置 body { host, port?, profileId? }
  public static class TestTlsProfile {
    @NotBlank(message = "host 不能为空")
    private String host;
    private Integer port;
    private Integer profileId;

    public String getHost() { return host; }
    public void setHost(String v) { this.host = v; }
    public Integer getPort() { return port; }
    public void setPort(Integer v) { this.port = v; }
    public Integer getProfileId() { return profileId; }
    public void setProfileId(Integer v) { this.profileId = v; }
  }

  // 批量检查代理 URL body { urls: [] }
  public static class BatchCheckUrls {
    private List<String> urls;

    public List<String> getUrls() { return urls; }
    public void setUrls(List<String> v) { this.urls = v; }
  }
}

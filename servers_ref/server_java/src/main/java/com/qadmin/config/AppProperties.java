package com.qadmin.config;

import org.springframework.boot.context.properties.ConfigurationProperties;
import org.springframework.stereotype.Component;

// 应用级配置，绑定 qadmin.* （对齐 NestJS env.ts）
@Component
@ConfigurationProperties(prefix = "qadmin")
public class AppProperties {

  private String apiPrefix;
  private String jwtSecret;
  private long tokenPeriod = 2592000;
  private long adminSessionMaxPeriod;
  private long adminSessionIdlePeriod;
  private boolean tenantEnable;
  private boolean demoEnv;
  private boolean openDoc;
  private String uploadPath;
  private boolean apiAccessLogEnable;
  private int apiAccessLogRetentionDays;
  private int apiErrorLogRetentionDays;
  private String fieldEncryptKey;
  private boolean disableCron;
  // i18n 错误码契约开关（docs/architecture.md 4.4，env I18N_ENABLED/I18N_DEFAULT_LANG/I18N_FORCE_LANG）
  private boolean i18nEnabled;
  private String i18nDefaultLang;
  private String i18nForceLang;
  // 性能诊断公开通道开关（env MON_DIAG_PUBLIC_ENABLED，默认 false → /monitor/diag/* 全 404）
  private boolean monDiagPublicEnabled;
  private boolean ipLocationEnable;
  // ClickHouse（仅分析用，弱依赖）：走 HTTP 接口（8123），url 留空则 CH 客户端永久 disabled（统计端点降级）
  // [人工决策-2026-06-20 17:26:57] 引入 ClickHouse（仅分析用，弱依赖），env CLICKHOUSE_URL/USER/PASSWORD/DATABASE/DDL_DIR
  private String clickhouseUrl;
  private String clickhouseUser;
  private String clickhousePassword;
  private String clickhouseDatabase;
  private String clickhouseDdlDir;

  public String getApiPrefix() { return apiPrefix; }
  public void setApiPrefix(String v) { this.apiPrefix = v; }

  public String getJwtSecret() { return jwtSecret; }
  public void setJwtSecret(String v) { this.jwtSecret = v; }

  public long getTokenPeriod() { return tokenPeriod; }
  public void setTokenPeriod(long v) { this.tokenPeriod = v; }

  public long getAdminSessionMaxPeriod() {
    return Math.max(60, adminSessionMaxPeriod > 0 ? adminSessionMaxPeriod : tokenPeriod);
  }
  public void setAdminSessionMaxPeriod(long v) { this.adminSessionMaxPeriod = v; }

  public long getAdminSessionIdlePeriod() {
    return Math.min(getAdminSessionMaxPeriod(), adminSessionIdlePeriod > 0 ? adminSessionIdlePeriod : 604800);
  }
  public void setAdminSessionIdlePeriod(long v) { this.adminSessionIdlePeriod = v; }

  public boolean isTenantEnable() { return tenantEnable; }
  public void setTenantEnable(boolean v) { this.tenantEnable = v; }

  public boolean isDemoEnv() { return demoEnv; }
  public void setDemoEnv(boolean v) { this.demoEnv = v; }

  public boolean isOpenDoc() { return openDoc; }
  public void setOpenDoc(boolean v) { this.openDoc = v; }

  public String getUploadPath() { return uploadPath; }
  public void setUploadPath(String v) { this.uploadPath = v; }

  public boolean isApiAccessLogEnable() { return apiAccessLogEnable; }
  public void setApiAccessLogEnable(boolean v) { this.apiAccessLogEnable = v; }

  public int getApiAccessLogRetentionDays() { return apiAccessLogRetentionDays; }
  public void setApiAccessLogRetentionDays(int v) { this.apiAccessLogRetentionDays = v; }

  public int getApiErrorLogRetentionDays() { return apiErrorLogRetentionDays; }
  public void setApiErrorLogRetentionDays(int v) { this.apiErrorLogRetentionDays = v; }

  public String getFieldEncryptKey() { return fieldEncryptKey; }
  public void setFieldEncryptKey(String v) { this.fieldEncryptKey = v; }

  public boolean isDisableCron() { return disableCron; }
  public void setDisableCron(boolean v) { this.disableCron = v; }

  // 是否按请求协商语言；false=永远用默认语言（大陆专用部署直接返中文）
  public boolean isI18nEnabled() { return i18nEnabled; }
  public void setI18nEnabled(boolean v) { this.i18nEnabled = v; }

  // 默认/回退语言（默认 zh-CN）
  public String getI18nDefaultLang() { return i18nDefaultLang; }
  public void setI18nDefaultLang(String v) { this.i18nDefaultLang = v; }

  // 强制锁定某语言（即使 enabled），优先级高于协商；空=不强制
  public String getI18nForceLang() { return i18nForceLang; }
  public void setI18nForceLang(String v) { this.i18nForceLang = v; }

  // 性能诊断公开通道是否开启（关闭时 /monitor/diag/* 全 404，对外不暴露端点存在）
  public boolean isMonDiagPublicEnabled() { return monDiagPublicEnabled; }
  public void setMonDiagPublicEnabled(boolean v) { this.monDiagPublicEnabled = v; }

  public boolean isIpLocationEnable() { return ipLocationEnable; }
  public void setIpLocationEnable(boolean v) { this.ipLocationEnable = v; }

  // ClickHouse HTTP 地址（默认 http://localhost:8123）；空 → CH 客户端 disabled，统计端点降级
  public String getClickhouseUrl() { return clickhouseUrl; }
  public void setClickhouseUrl(String v) { this.clickhouseUrl = v; }

  public String getClickhouseUser() { return clickhouseUser; }
  public void setClickhouseUser(String v) { this.clickhouseUser = v; }

  public String getClickhousePassword() { return clickhousePassword; }
  public void setClickhousePassword(String v) { this.clickhousePassword = v; }

  // 目标库（dev=qadmin_dev / prod=qadmin）
  public String getClickhouseDatabase() { return clickhouseDatabase; }
  public void setClickhouseDatabase(String v) { this.clickhouseDatabase = v; }

  // clickhouse_ddl.sql 所在目录（空则按 cwd 推导 ../../server_data/shared/clickhouse）
  public String getClickhouseDdlDir() { return clickhouseDdlDir; }
  public void setClickhouseDdlDir(String v) { this.clickhouseDdlDir = v; }
}

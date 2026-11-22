package com.qadmin.biz.proxy.entity;

import java.util.List;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.baomidou.mybatisplus.extension.handlers.JacksonTypeHandler;
import com.qadmin.common.TenantBaseEntity;

// TLS 指纹配置实体（对齐 NestJS TlsFingerprintProfile，表 biz_tls_fingerprint_profile，物理删）
// utls 深度指纹字段（*_raw uint16 数组）为 Go 专用，Java 不构造 utls ClientHello：只做数据透传管理，不参与握手
@TableName(value = "biz_tls_fingerprint_profile", autoResultMap = true)
public class TlsFingerprintProfile extends TenantBaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  @TableField("name")
  private String name;

  @TableField("description")
  private String description;

  // OpenSSL cipher 字符串
  @TableField("ciphers")
  private String ciphers;

  @TableField("ecdh_curve")
  private String ecdhCurve;

  @TableField("sigalgs")
  private String sigalgs;

  // ALPN 协议列表（json）
  @TableField(value = "alpn_protocols", typeHandler = JacksonTypeHandler.class)
  private List<String> alpnProtocols;

  @TableField("min_version")
  private String minVersion;

  @TableField("max_version")
  private String maxVersion;

  // ===== Go utls 深度指纹字段（Java 透传不使用）=====
  @TableField("enable_grease")
  private Integer enableGrease;

  @TableField(value = "cipher_suites_raw", typeHandler = JacksonTypeHandler.class)
  private List<Integer> cipherSuitesRaw;

  @TableField(value = "curves_raw", typeHandler = JacksonTypeHandler.class)
  private List<Integer> curvesRaw;

  @TableField(value = "point_formats", typeHandler = JacksonTypeHandler.class)
  private List<Integer> pointFormats;

  @TableField(value = "signature_algs_raw", typeHandler = JacksonTypeHandler.class)
  private List<Integer> signatureAlgsRaw;

  @TableField(value = "supported_versions", typeHandler = JacksonTypeHandler.class)
  private List<Integer> supportedVersions;

  @TableField(value = "key_share_groups", typeHandler = JacksonTypeHandler.class)
  private List<Integer> keyShareGroups;

  @TableField(value = "psk_modes", typeHandler = JacksonTypeHandler.class)
  private List<Integer> pskModes;

  @TableField(value = "extensions", typeHandler = JacksonTypeHandler.class)
  private List<Integer> extensions;

  // 内置配置(不可删)
  @TableField("is_builtin")
  private Integer isBuiltin;

  @TableField("status")
  private Integer status;

  @TableField("sort")
  private Integer sort;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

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

  public Integer getEnableGrease() { return enableGrease; }
  public void setEnableGrease(Integer v) { this.enableGrease = v; }

  public List<Integer> getCipherSuitesRaw() { return cipherSuitesRaw; }
  public void setCipherSuitesRaw(List<Integer> v) { this.cipherSuitesRaw = v; }

  public List<Integer> getCurvesRaw() { return curvesRaw; }
  public void setCurvesRaw(List<Integer> v) { this.curvesRaw = v; }

  public List<Integer> getPointFormats() { return pointFormats; }
  public void setPointFormats(List<Integer> v) { this.pointFormats = v; }

  public List<Integer> getSignatureAlgsRaw() { return signatureAlgsRaw; }
  public void setSignatureAlgsRaw(List<Integer> v) { this.signatureAlgsRaw = v; }

  public List<Integer> getSupportedVersions() { return supportedVersions; }
  public void setSupportedVersions(List<Integer> v) { this.supportedVersions = v; }

  public List<Integer> getKeyShareGroups() { return keyShareGroups; }
  public void setKeyShareGroups(List<Integer> v) { this.keyShareGroups = v; }

  public List<Integer> getPskModes() { return pskModes; }
  public void setPskModes(List<Integer> v) { this.pskModes = v; }

  public List<Integer> getExtensions() { return extensions; }
  public void setExtensions(List<Integer> v) { this.extensions = v; }

  public Integer getIsBuiltin() { return isBuiltin; }
  public void setIsBuiltin(Integer v) { this.isBuiltin = v; }

  public Integer getStatus() { return status; }
  public void setStatus(Integer v) { this.status = v; }

  public Integer getSort() { return sort; }
  public void setSort(Integer v) { this.sort = v; }
}

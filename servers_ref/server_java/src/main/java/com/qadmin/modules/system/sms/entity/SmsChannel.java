package com.qadmin.modules.system.sms.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.fasterxml.jackson.annotation.JsonIgnore;
import com.qadmin.common.BaseEntity;

// 短信渠道实体（对齐 NestJS sms_channel.entity.ts，旧表名 sms_channel，无前缀，物理删）
// 列均下划线命名与 init.sql 一致，仅驼峰属性 apiUrl/apiKey/apiSecret 需 @TableField 显式列名
@TableName("sms_channel")
public class SmsChannel extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  // 短信签名
  @TableField("signature")
  private String signature;

  // 渠道编码（debug/http/aliyun/tencent）
  @TableField("code")
  private String code;

  // HTTP 渠道网关地址
  @TableField("api_url")
  private String apiUrl;

  // accessKey，序列化时隐藏（防查询接口明文回吐凭据）
  @TableField("api_key")
  @JsonIgnore
  private String apiKey;

  // accessSecret，序列化时隐藏（防查询接口明文回吐凭据）
  @TableField("api_secret")
  @JsonIgnore
  private String apiSecret;

  // 状态（0正常 1停用）
  @TableField("status")
  private String status;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public String getSignature() { return signature; }
  public void setSignature(String v) { this.signature = v; }

  public String getCode() { return code; }
  public void setCode(String v) { this.code = v; }

  public String getApiUrl() { return apiUrl; }
  public void setApiUrl(String v) { this.apiUrl = v; }

  public String getApiKey() { return apiKey; }
  public void setApiKey(String v) { this.apiKey = v; }

  public String getApiSecret() { return apiSecret; }
  public void setApiSecret(String v) { this.apiSecret = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }
}

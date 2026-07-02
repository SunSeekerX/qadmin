package com.qadmin.modules.system.sms.dto;

import java.util.Map;

import com.qadmin.common.PageQuery;
import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.NotNull;

// 短信模块 DTO 集中文件（对齐 NestJS sms/sms.dto.ts）
public class SmsDto {

  private SmsDto() {}

  // ========== 渠道 ==========

  // 新增渠道（对齐 ReqAddSmsChannelDto，OmitType id）
  public static class ReqAddSmsChannel {
    private String signature;
    @NotBlank
    private String code;
    private String apiUrl;
    private String apiKey;
    private String apiSecret;
    private String status;
    private String remark;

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

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 编辑渠道（对齐 ReqUpdateSmsChannelDto，含 id）
  public static class ReqUpdateSmsChannel extends ReqAddSmsChannel {
    @NotNull
    private Integer id;

    public Integer getId() { return id; }
    public void setId(Integer v) { this.id = v; }
  }

  // 分页查询渠道（对齐 ReqSmsChannelListDto）：签名/状态
  public static class ReqSmsChannelList extends PageQuery {
    private String signature;
    private String status;

    public String getSignature() { return signature; }
    public void setSignature(String v) { this.signature = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // ========== 模板 ==========

  // 新增模板（对齐 ReqAddSmsTemplateDto，OmitType id）
  public static class ReqAddSmsTemplate {
    @NotBlank
    private String code;
    private String name;
    @NotBlank
    private String content;
    private String apiTemplateId;
    private Integer channelId;
    private String status;
    private String remark;

    public String getCode() { return code; }
    public void setCode(String v) { this.code = v; }

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getContent() { return content; }
    public void setContent(String v) { this.content = v; }

    public String getApiTemplateId() { return apiTemplateId; }
    public void setApiTemplateId(String v) { this.apiTemplateId = v; }

    public Integer getChannelId() { return channelId; }
    public void setChannelId(Integer v) { this.channelId = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 编辑模板（对齐 ReqUpdateSmsTemplateDto，含 id）
  public static class ReqUpdateSmsTemplate extends ReqAddSmsTemplate {
    @NotNull
    private Integer id;

    public Integer getId() { return id; }
    public void setId(Integer v) { this.id = v; }
  }

  // 分页查询模板（对齐 ReqSmsTemplateListDto）：模板编码/状态
  public static class ReqSmsTemplateList extends PageQuery {
    private String code;
    private String status;

    public String getCode() { return code; }
    public void setCode(String v) { this.code = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // ========== 日志 / 发送 ==========

  // 分页查询发送日志（对齐 ReqSmsLogListDto）：手机号/发送状态
  public static class ReqSmsLogList extends PageQuery {
    private String mobile;
    private String sendStatus;

    public String getMobile() { return mobile; }
    public void setMobile(String v) { this.mobile = v; }

    public String getSendStatus() { return sendStatus; }
    public void setSendStatus(String v) { this.sendStatus = v; }
  }

  // 发送测试短信（对齐 ReqSendSmsDto）
  public static class ReqSendSms {
    @NotBlank
    private String mobile;
    @NotBlank
    private String templateCode;
    private Map<String, Object> params;

    public String getMobile() { return mobile; }
    public void setMobile(String v) { this.mobile = v; }

    public String getTemplateCode() { return templateCode; }
    public void setTemplateCode(String v) { this.templateCode = v; }

    public Map<String, Object> getParams() { return params; }
    public void setParams(Map<String, Object> v) { this.params = v; }
  }
}

package com.qadmin.modules.system.mail.dto;

import java.util.Map;

import com.qadmin.common.PageQuery;

// 邮件模块 DTO 集中文件（对齐 NestJS mail.dto.ts，集中单文件不按子域拆）
public class MailDto {

  private MailDto() {}

  // ========== 账号 ==========

  // 新增账号（对齐 ReqAddMailAccountDto = OmitType(MailAccount,['id'])）
  public static class ReqSaveMailAccount {
    private Integer id;
    private String name;
    private String mail;
    private String username;
    private String password;
    private String host;
    private Integer port;
    private String ssl;
    private String status;
    private String remark;

    public Integer getId() { return id; }
    public void setId(Integer v) { this.id = v; }

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getMail() { return mail; }
    public void setMail(String v) { this.mail = v; }

    public String getUsername() { return username; }
    public void setUsername(String v) { this.username = v; }

    public String getPassword() { return password; }
    public void setPassword(String v) { this.password = v; }

    public String getHost() { return host; }
    public void setHost(String v) { this.host = v; }

    public Integer getPort() { return port; }
    public void setPort(Integer v) { this.port = v; }

    public String getSsl() { return ssl; }
    public void setSsl(String v) { this.ssl = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 查询账号列表（对齐 ReqMailAccountListDto）
  public static class ReqMailAccountList extends PageQuery {
    private String mail;
    private String status;

    public String getMail() { return mail; }
    public void setMail(String v) { this.mail = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // ========== 模板 ==========

  // 新增/编辑模板（对齐 ReqAddMailTemplateDto，编辑时带 id）
  public static class ReqSaveMailTemplate {
    private Integer id;
    private String code;
    private String name;
    private String nickname;
    private String title;
    private String content;
    private Integer accountId;
    private String status;
    private String remark;

    public Integer getId() { return id; }
    public void setId(Integer v) { this.id = v; }

    public String getCode() { return code; }
    public void setCode(String v) { this.code = v; }

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getNickname() { return nickname; }
    public void setNickname(String v) { this.nickname = v; }

    public String getTitle() { return title; }
    public void setTitle(String v) { this.title = v; }

    public String getContent() { return content; }
    public void setContent(String v) { this.content = v; }

    public Integer getAccountId() { return accountId; }
    public void setAccountId(Integer v) { this.accountId = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 查询模板列表（对齐 ReqMailTemplateListDto）
  public static class ReqMailTemplateList extends PageQuery {
    private String code;
    private String status;

    public String getCode() { return code; }
    public void setCode(String v) { this.code = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // ========== 日志 / 发送 ==========

  // 查询发送日志列表（对齐 ReqMailLogListDto）
  public static class ReqMailLogList extends PageQuery {
    private String toMail;
    private String sendStatus;

    public String getToMail() { return toMail; }
    public void setToMail(String v) { this.toMail = v; }

    public String getSendStatus() { return sendStatus; }
    public void setSendStatus(String v) { this.sendStatus = v; }
  }

  // 发送测试邮件（对齐 ReqSendMailDto）
  public static class ReqSendMail {
    private String to;
    private String templateCode;
    private Map<String, Object> params;

    public String getTo() { return to; }
    public void setTo(String v) { this.to = v; }

    public String getTemplateCode() { return templateCode; }
    public void setTemplateCode(String v) { this.templateCode = v; }

    public Map<String, Object> getParams() { return params; }
    public void setParams(Map<String, Object> v) { this.params = v; }
  }
}

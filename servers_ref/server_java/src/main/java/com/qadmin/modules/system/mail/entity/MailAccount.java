package com.qadmin.modules.system.mail.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.fasterxml.jackson.annotation.JsonIgnore;
import com.qadmin.common.BaseEntity;

// 邮箱账号实体（对齐 NestJS mail_account.entity.ts，旧表名 mail_account，物理删，无租户列 → BaseEntity）
@TableName("mail_account")
public class MailAccount extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  @TableField("name")
  private String name;

  @TableField("mail")
  private String mail;

  @TableField("username")
  private String username;

  // SMTP 密码，序列化时隐藏
  @TableField("password")
  @JsonIgnore
  private String password;

  @TableField("host")
  private String host;

  @TableField("port")
  private Integer port;

  // 是否 SSL（0否 1是）。ssl 是 MySQL 保留字，列名加反引号防 SQL 语法错
  @TableField("`ssl`")
  private String ssl;

  // 状态（0正常 1停用）
  @TableField("status")
  private String status;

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
}

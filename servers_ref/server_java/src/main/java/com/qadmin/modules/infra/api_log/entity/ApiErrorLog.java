package com.qadmin.modules.infra.api_log.entity;

import java.time.LocalDateTime;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;

// API 错误日志实体（对齐 NestJS api_error_log.entity.ts）。纯日志表无基类，记录服务端异常堆栈
@TableName("api_error_log")
public class ApiErrorLog {

  @TableId(value = "id", type = IdType.AUTO)
  private Long id;

  @TableField("user_id")
  private Integer userId;

  @TableField("request_method")
  private String requestMethod;

  @TableField("request_url")
  private String requestUrl;

  @TableField("request_params")
  private String requestParams;

  @TableField("user_ip")
  private String userIp;

  @TableField("user_agent")
  private String userAgent;

  @TableField("exception_name")
  private String exceptionName;

  @TableField("exception_message")
  private String exceptionMessage;

  @TableField("exception_stack_trace")
  private String exceptionStackTrace;

  // 处理状态（0未处理 1已处理 2已忽略）
  @TableField("process_status")
  private String processStatus;

  @TableField("create_time")
  private LocalDateTime createTime;

  public Long getId() { return id; }
  public void setId(Long v) { this.id = v; }

  public Integer getUserId() { return userId; }
  public void setUserId(Integer v) { this.userId = v; }

  public String getRequestMethod() { return requestMethod; }
  public void setRequestMethod(String v) { this.requestMethod = v; }

  public String getRequestUrl() { return requestUrl; }
  public void setRequestUrl(String v) { this.requestUrl = v; }

  public String getRequestParams() { return requestParams; }
  public void setRequestParams(String v) { this.requestParams = v; }

  public String getUserIp() { return userIp; }
  public void setUserIp(String v) { this.userIp = v; }

  public String getUserAgent() { return userAgent; }
  public void setUserAgent(String v) { this.userAgent = v; }

  public String getExceptionName() { return exceptionName; }
  public void setExceptionName(String v) { this.exceptionName = v; }

  public String getExceptionMessage() { return exceptionMessage; }
  public void setExceptionMessage(String v) { this.exceptionMessage = v; }

  public String getExceptionStackTrace() { return exceptionStackTrace; }
  public void setExceptionStackTrace(String v) { this.exceptionStackTrace = v; }

  public String getProcessStatus() { return processStatus; }
  public void setProcessStatus(String v) { this.processStatus = v; }

  public LocalDateTime getCreateTime() { return createTime; }
  public void setCreateTime(LocalDateTime v) { this.createTime = v; }
}

package com.qadmin.modules.infra.api_log.entity;

import java.time.LocalDateTime;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;

// API 访问日志实体（对齐 NestJS api_access_log.entity.ts）。纯日志表无基类，列名全下划线无需显式映射
@TableName("api_access_log")
public class ApiAccessLog {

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

  @TableField("status")
  private Integer status;

  @TableField("result_code")
  private Integer resultCode;

  @TableField("result_msg")
  private String resultMsg;

  @TableField("duration")
  private Integer duration;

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

  public Integer getStatus() { return status; }
  public void setStatus(Integer v) { this.status = v; }

  public Integer getResultCode() { return resultCode; }
  public void setResultCode(Integer v) { this.resultCode = v; }

  public String getResultMsg() { return resultMsg; }
  public void setResultMsg(String v) { this.resultMsg = v; }

  public Integer getDuration() { return duration; }
  public void setDuration(Integer v) { this.duration = v; }

  public LocalDateTime getCreateTime() { return createTime; }
  public void setCreateTime(LocalDateTime v) { this.createTime = v; }
}

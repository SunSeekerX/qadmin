package com.qadmin.modules.monitor.log.dto;

import com.qadmin.common.PageQuery;

// 日志模块查询 DTO（对齐 NestJS req-log.dto.ts）。时间区间 beginTime/endTime 由控制器单独绑定
public final class LogDto {

  private LogDto() {}

  // 分页查询操作日志
  public static class ReqOperLog extends PageQuery {
    private String title;
    private String operName;
    private String businessType;
    private Integer status;
    private String beginTime;
    private String endTime;

    public String getTitle() { return title; }
    public void setTitle(String v) { this.title = v; }

    public String getOperName() { return operName; }
    public void setOperName(String v) { this.operName = v; }

    public String getBusinessType() { return businessType; }
    public void setBusinessType(String v) { this.businessType = v; }

    public Integer getStatus() { return status; }
    public void setStatus(Integer v) { this.status = v; }

    public String getBeginTime() { return beginTime; }
    public void setBeginTime(String v) { this.beginTime = v; }

    public String getEndTime() { return endTime; }
    public void setEndTime(String v) { this.endTime = v; }
  }

  // 分页查询登录日志
  public static class ReqLogininfor extends PageQuery {
    private String ipaddr;
    private String userName;
    private String status;
    private String beginTime;
    private String endTime;

    public String getIpaddr() { return ipaddr; }
    public void setIpaddr(String v) { this.ipaddr = v; }

    public String getUserName() { return userName; }
    public void setUserName(String v) { this.userName = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getBeginTime() { return beginTime; }
    public void setBeginTime(String v) { this.beginTime = v; }

    public String getEndTime() { return endTime; }
    public void setEndTime(String v) { this.endTime = v; }
  }
}

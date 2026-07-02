package com.qadmin.modules.infra.api_log.dto;

import com.qadmin.common.PageQuery;

// API 日志查询 DTO（对齐 NestJS api_log.dto.ts）。时间区间 beginTime/endTime 由控制器单独绑定
public final class ApiLogDto {

  private ApiLogDto() {}

  // 分页查询访问日志（requestUrl 模糊、userId 精确、时间区间）
  public static class ReqApiAccessLogList extends PageQuery {
    private String requestUrl;
    private Integer userId;
    private String beginTime;
    private String endTime;

    public String getRequestUrl() { return requestUrl; }
    public void setRequestUrl(String v) { this.requestUrl = v; }

    public Integer getUserId() { return userId; }
    public void setUserId(Integer v) { this.userId = v; }

    public String getBeginTime() { return beginTime; }
    public void setBeginTime(String v) { this.beginTime = v; }

    public String getEndTime() { return endTime; }
    public void setEndTime(String v) { this.endTime = v; }
  }

  // 分页查询错误日志（requestUrl 模糊、processStatus 精确）
  public static class ReqApiErrorLogList extends PageQuery {
    private String requestUrl;
    private String processStatus;

    public String getRequestUrl() { return requestUrl; }
    public void setRequestUrl(String v) { this.requestUrl = v; }

    public String getProcessStatus() { return processStatus; }
    public void setProcessStatus(String v) { this.processStatus = v; }
  }
}

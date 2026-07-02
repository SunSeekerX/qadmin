package com.qadmin.modules.monitor.job.dto;

import com.qadmin.common.PageQuery;

// 定时任务模块查询/操作 DTO 集中文件（对齐 NestJS job/dto/req-job.dto.ts）
// 新增/编辑直接用 Job 实体接收（对齐 NestJS controller @Body() Job），故此处只放列表/状态/run/日志 DTO
public final class JobDto {

  private JobDto() {}

  // 分页查询任务列表（对齐 ReqJobListDto）
  public static class ReqJobList extends PageQuery {
    private String jobName;
    private String jobGroup;
    private String status;

    public String getJobName() { return jobName; }
    public void setJobName(String v) { this.jobName = v; }

    public String getJobGroup() { return jobGroup; }
    public void setJobGroup(String v) { this.jobGroup = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // 更新任务状态（对齐 ReqChangStatusDto）
  public static class ReqChangeStatus {
    private Integer jobId;
    private String status;

    public Integer getJobId() { return jobId; }
    public void setJobId(Integer v) { this.jobId = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // 执行一次任务（对齐 ReqJobRunDto，jobGroup 仅前端透传，调度按 jobId）
  public static class ReqJobRun {
    private String jobGroup;
    private Integer jobId;

    public String getJobGroup() { return jobGroup; }
    public void setJobGroup(String v) { this.jobGroup = v; }

    public Integer getJobId() { return jobId; }
    public void setJobId(Integer v) { this.jobId = v; }
  }

  // 分页查询任务调度日志（对齐 ReqJobLogList，时间区间 beginTime/endTime 由控制器单独绑定）
  public static class ReqJobLogList extends PageQuery {
    private String jobName;
    private String jobGroup;
    private String status;
    private String beginTime;
    private String endTime;

    public String getJobName() { return jobName; }
    public void setJobName(String v) { this.jobName = v; }

    public String getJobGroup() { return jobGroup; }
    public void setJobGroup(String v) { this.jobGroup = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getBeginTime() { return beginTime; }
    public void setBeginTime(String v) { this.beginTime = v; }

    public String getEndTime() { return endTime; }
    public void setEndTime(String v) { this.endTime = v; }
  }
}

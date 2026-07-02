package com.qadmin.modules.monitor.job.entity;

import java.time.LocalDateTime;

import com.alibaba.excel.annotation.ExcelProperty;
import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;

// 任务调度日志实体（对齐 NestJS job_log.entity.ts，表名 mon_job_log，物理删）
// 表无基类列（仅 create_time，无 update_time/remark/version/create_by/update_by），故不继承 BaseEntity，create_time 由代码显式 set
@TableName("mon_job_log")
public class JobLog {

  @TableId(value = "job_log_id", type = IdType.AUTO)
  @ExcelProperty("任务日志ID")
  private Integer jobLogId;

  @TableField("job_name")
  @ExcelProperty("任务名称")
  private String jobName;

  @TableField("job_group")
  @ExcelProperty("任务组名")
  private String jobGroup;

  @TableField("invoke_target")
  @ExcelProperty("调用目标字符串")
  private String invokeTarget;

  @TableField("job_message")
  @ExcelProperty("日志信息")
  private String jobMessage;

  // 执行状态（0正常 1失败）
  @TableField("status")
  @ExcelProperty("执行状态")
  private String status;

  @TableField("exception_info")
  @ExcelProperty("异常信息")
  private String exceptionInfo;

  @TableField("create_time")
  @ExcelProperty("创建时间")
  private LocalDateTime createTime;

  public Integer getJobLogId() { return jobLogId; }
  public void setJobLogId(Integer v) { this.jobLogId = v; }

  public String getJobName() { return jobName; }
  public void setJobName(String v) { this.jobName = v; }

  public String getJobGroup() { return jobGroup; }
  public void setJobGroup(String v) { this.jobGroup = v; }

  public String getInvokeTarget() { return invokeTarget; }
  public void setInvokeTarget(String v) { this.invokeTarget = v; }

  public String getJobMessage() { return jobMessage; }
  public void setJobMessage(String v) { this.jobMessage = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }

  public String getExceptionInfo() { return exceptionInfo; }
  public void setExceptionInfo(String v) { this.exceptionInfo = v; }

  public LocalDateTime getCreateTime() { return createTime; }
  public void setCreateTime(LocalDateTime v) { this.createTime = v; }
}

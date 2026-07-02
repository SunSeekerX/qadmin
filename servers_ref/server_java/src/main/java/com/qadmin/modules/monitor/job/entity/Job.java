package com.qadmin.modules.monitor.job.entity;

import com.alibaba.excel.annotation.ExcelIgnore;
import com.alibaba.excel.annotation.ExcelProperty;
import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 定时任务实体（对齐 NestJS job.entity.ts，表名 sys_job，物理删，无软删列）
// 列以 init.sql（含 tenant_scope）为准；基类列 create_time/update_time/remark/version/create_by/update_by 与表一致
@TableName("sys_job")
public class Job extends BaseEntity {

  @TableId(value = "job_id", type = IdType.AUTO)
  @ExcelProperty("任务ID")
  private Integer jobId;

  @TableField("job_name")
  @ExcelProperty("任务名称")
  private String jobName;

  @TableField("job_group")
  @ExcelProperty("任务组名")
  private String jobGroup;

  @TableField("invoke_target")
  @ExcelProperty("调用目标字符串")
  private String invokeTarget;

  @TableField("cron_expression")
  @ExcelProperty("cron执行表达式")
  private String cronExpression;

  // 计划执行错误策略（1立即执行 2执行一次 3放弃执行）
  @TableField("misfire_policy")
  @ExcelProperty("计划执行错误策略")
  private String misfirePolicy;

  // 是否并发执行（0允许 1禁止）
  @TableField("concurrent")
  @ExcelIgnore
  private String concurrent;

  // 状态（0正常 1暂停）
  @TableField("status")
  @ExcelProperty("状态")
  private String status;

  // 租户范围（0系统级忽略租户 1按租户遍历执行），init.sql sys_job 定义列
  @TableField("tenant_scope")
  @ExcelIgnore
  private String tenantScope;

  public Integer getJobId() { return jobId; }
  public void setJobId(Integer v) { this.jobId = v; }

  public String getJobName() { return jobName; }
  public void setJobName(String v) { this.jobName = v; }

  public String getJobGroup() { return jobGroup; }
  public void setJobGroup(String v) { this.jobGroup = v; }

  public String getInvokeTarget() { return invokeTarget; }
  public void setInvokeTarget(String v) { this.invokeTarget = v; }

  public String getCronExpression() { return cronExpression; }
  public void setCronExpression(String v) { this.cronExpression = v; }

  public String getMisfirePolicy() { return misfirePolicy; }
  public void setMisfirePolicy(String v) { this.misfirePolicy = v; }

  public String getConcurrent() { return concurrent; }
  public void setConcurrent(String v) { this.concurrent = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }

  public String getTenantScope() { return tenantScope; }
  public void setTenantScope(String v) { this.tenantScope = v; }
}

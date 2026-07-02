package com.qadmin.modules.monitor.job;

import java.util.ArrayList;
import java.util.List;

import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.Keep;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.monitor.job.dto.JobDto;
import com.qadmin.modules.monitor.job.entity.Job;
import com.qadmin.modules.monitor.job.entity.JobLog;
import com.qadmin.modules.monitor.job.excel.JobExcelUtil;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;
import jakarta.servlet.http.HttpServletResponse;

// 任务管理控制器（对齐 NestJS job.controller.ts，路由前缀 monitor）
// 路由顺序：固定路径 job/list、job/run、job/changeStatus、job/export 须声明在 job/{jobId} 通配前；jobLog/clean 在 jobLog/{jobLogIds} 前
@RestController
@RequestMapping("monitor")
public class JobController {

  private final JobService jobService;

  public JobController(JobService jobService) {
    this.jobService = jobService;
  }

  // ========== 定时任务 ==========

  // 分页查询任务列表
  @GetMapping("/job/list")
  @RequiresPermissions("monitor:job:query")
  public PageTable jobList(@ModelAttribute JobDto.ReqJobList query) {
    return jobService.jobList(query);
  }

  // 执行一次（手动触发，不抢锁）。须声明在 job/{jobId} 之前
  @PutMapping("/job/run")
  @RepeatSubmit
  @RequiresPermissions("monitor:job:edit")
  public Object run(@RequestBody JobDto.ReqJobRun dto) {
    Job job = jobService.oneJob(dto.getJobId());
    jobService.once(job);
    return com.qadmin.common.Ok.success();
  }

  // 更改任务状态。须声明在 job/{jobId} 之前
  @PutMapping("/job/changeStatus")
  @RepeatSubmit
  @RequiresPermissions("monitor:job:changeStatus")
  public Object changeStatus(@RequestBody JobDto.ReqChangeStatus dto) {
    jobService.changeStatus(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 导出定时任务（xlsx）。须声明在 job/{jobId} 之前
  @PostMapping("/job/export")
  @RepeatSubmit
  @RequiresPermissions("monitor:job:export")
  @Keep
  public void exportJob(@ModelAttribute JobDto.ReqJobList query, HttpServletResponse response) {
    // 对齐 NestJS：导出当前页 rows（前端 download 透传当前 pageNum/pageSize）
    List<?> rows = jobService.jobList(query).getRows();
    @SuppressWarnings("unchecked")
    List<Job> jobs = (List<Job>) rows;
    JobExcelUtil.exportJob(response, jobs);
  }

  // 通过 id 查任务（编辑回显）。须声明在 job/list 等固定路径之后
  @GetMapping("/job/{jobId}")
  @RequiresPermissions("monitor:job:query")
  public DataObj<Job> oneJob(@PathVariable Integer jobId) {
    return DataObj.create(jobService.oneJob(jobId));
  }

  // 新增任务
  @PostMapping("/job")
  @RepeatSubmit
  @RequiresPermissions("monitor:job:add")
  public Object addJob(@RequestBody Job job) {
    jobService.addJob(job, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑任务
  @PutMapping("/job")
  @RepeatSubmit
  @RequiresPermissions("monitor:job:edit")
  public Object updateJob(@RequestBody Job job) {
    jobService.updateJob(job, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除任务（批量，逗号串）
  @DeleteMapping("/job/{jobIds}")
  @RequiresPermissions("monitor:job:remove")
  public Object deleteJob(@PathVariable String jobIds) {
    jobService.deleteJob(splitIds(jobIds));
    return com.qadmin.common.Ok.success();
  }

  // ========== 调度日志 ==========

  // 分页查询任务调度日志
  @GetMapping("/jobLog/list")
  @RequiresPermissions("monitor:job:query")
  public PageTable jobLogList(@ModelAttribute JobDto.ReqJobLogList query,
                             @RequestParam(value = "params[beginTime]", required = false) String beginTime,
                             @RequestParam(value = "params[endTime]", required = false) String endTime) {
    query.setBeginTime(beginTime);
    query.setEndTime(endTime);
    return jobService.jobLogList(query);
  }

  // 清空任务调度日志（须声明在 jobLog/{jobLogIds} 通配前）
  @DeleteMapping("/jobLog/clean")
  @RequiresPermissions("monitor:job:remove")
  public Object cleanJobLog() {
    jobService.cleanJobLog();
    return com.qadmin.common.Ok.success();
  }

  // 导出调度日志（xlsx）。须声明在 jobLog/{jobLogIds} 通配前
  @PostMapping("/jobLog/export")
  @RequiresPermissions("monitor:job:export")
  @RepeatSubmit
  @Keep
  public void exportJobLog(@ModelAttribute JobDto.ReqJobLogList query,
                           @RequestParam(value = "params[beginTime]", required = false) String beginTime,
                           @RequestParam(value = "params[endTime]", required = false) String endTime,
                           HttpServletResponse response) {
    query.setBeginTime(beginTime);
    query.setEndTime(endTime);
    @SuppressWarnings("unchecked")
    List<JobLog> logs = (List<JobLog>) jobService.jobLogList(query).getRows();
    JobExcelUtil.exportJobLog(response, logs);
  }

  // 删除调度日志（批量，逗号串）
  @DeleteMapping("/jobLog/{jobLogIds}")
  @RequiresPermissions("monitor:job:remove")
  public Object deleteJobLog(@PathVariable String jobLogIds) {
    jobService.deleteJobLog(splitIds(jobLogIds));
    return com.qadmin.common.Ok.success();
  }

  // 逗号串 → id 列表
  private List<Integer> splitIds(String ids) {
    List<Integer> list = new ArrayList<>();
    if (ids == null || ids.isEmpty()) return list;
    for (String s : ids.split(",")) {
      String t = s.trim();
      if (!t.isEmpty()) list.add(Integer.valueOf(t));
    }
    return list;
  }
}

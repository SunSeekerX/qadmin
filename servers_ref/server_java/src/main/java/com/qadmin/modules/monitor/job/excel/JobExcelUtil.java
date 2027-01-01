package com.qadmin.modules.monitor.job.excel;

import java.time.format.DateTimeFormatter;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

import com.qadmin.common.ExcelResponseUtil;
import com.qadmin.modules.monitor.job.entity.Job;
import com.qadmin.modules.monitor.job.entity.JobLog;
import jakarta.servlet.http.HttpServletResponse;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

// 定时任务/调度日志导出工具（显式组装列，规避 Job 继承 BaseEntity 导致父类字段被 easyexcel 默认导出）
// 列对齐 NestJS @Excel：Job=任务名称/任务组名/调用目标/cron/计划执行错误策略/状态；JobLog=任务名称/任务组名/调用目标/日志信息/执行状态/异常信息/创建时间
public final class JobExcelUtil {

  private static final Logger log = LoggerFactory.getLogger(JobExcelUtil.class);

  private JobExcelUtil() {}

  private static final DateTimeFormatter TIME_FMT = DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss");

  private static final String[] JOB_NAMES = {"任务名称", "任务组名", "调用目标字符串", "cron执行表达式", "计划执行错误策略", "状态", "创建时间", "创建人", "备注"};
  private static final String[] JOB_LOG_NAMES = {"任务名称", "任务组名", "调用目标字符串", "日志信息", "执行状态", "异常信息", "创建时间"};

  // 导出定时任务列表为 xlsx（导出原始值，不做字典翻译，对齐 ExcelExporter 口径）
  public static void exportJob(HttpServletResponse response, List<Job> jobs) {
    List<List<Object>> rows = new ArrayList<>();
    for (Job job : jobs) {
      List<Object> row = new ArrayList<>();
      row.add(job.getJobName());
      row.add(job.getJobGroup());
      row.add(job.getInvokeTarget());
      row.add(job.getCronExpression());
      row.add(mapMisfirePolicy(job.getMisfirePolicy()));
      row.add(mapJobStatus(job.getStatus()));
      row.add(job.getCreateTime() == null ? "" : job.getCreateTime().format(TIME_FMT));
      row.add(job.getCreateBy());
      row.add(job.getRemark());
      rows.add(row);
    }
    ExcelResponseUtil.write(response, "job", buildHead(JOB_NAMES), rows, log);
  }

  // 导出调度日志列表为 xlsx
  public static void exportJobLog(HttpServletResponse response, List<JobLog> logs) {
    List<List<Object>> rows = new ArrayList<>();
    for (JobLog jobLog : logs) {
      List<Object> row = new ArrayList<>();
      row.add(jobLog.getJobName());
      row.add(jobLog.getJobGroup());
      row.add(jobLog.getInvokeTarget());
      row.add(jobLog.getJobMessage());
      row.add(mapLogStatus(jobLog.getStatus()));
      row.add(jobLog.getExceptionInfo());
      row.add(jobLog.getCreateTime() == null ? "" : jobLog.getCreateTime().format(TIME_FMT));
      rows.add(row);
    }
    ExcelResponseUtil.write(response, "job_log", buildHead(JOB_LOG_NAMES), rows, log);
  }

  // 单行表头转 easyexcel 的 List<List<String>>
  private static List<List<String>> buildHead(String[] names) {
    List<List<String>> head = new ArrayList<>();
    for (String name : names) head.add(Collections.singletonList(name));
    return head;
  }

  private static String mapMisfirePolicy(String value) {
    return switch (value == null ? "3" : value) {
      case "1" -> "立即执行";
      case "2" -> "执行一次";
      default -> "放弃执行";
    };
  }

  private static String mapJobStatus(String value) {
    return "0".equals(value) ? "正常" : "暂停";
  }

  private static String mapLogStatus(String value) {
    return "0".equals(value) ? "成功" : "失败";
  }
}

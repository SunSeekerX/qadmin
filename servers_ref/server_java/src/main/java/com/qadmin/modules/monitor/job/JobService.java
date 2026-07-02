package com.qadmin.modules.monitor.job;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.time.ZonedDateTime;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.common.TenantContext;
import com.qadmin.common.TimeUtil;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.monitor.job.dto.JobDto;
import com.qadmin.modules.monitor.job.entity.Job;
import com.qadmin.modules.monitor.job.entity.JobLog;
import com.qadmin.modules.monitor.job.mapper.JobLogMapper;
import com.qadmin.modules.monitor.job.mapper.JobMapper;
import com.qadmin.modules.system.tenant.TenantService;
import com.qadmin.shared.DistributedLock;
import com.qadmin.shared.SysRedisKeys;
import com.qadmin.shared.RedisService;
import jakarta.annotation.PostConstruct;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.scheduling.support.CronExpression;
import org.springframework.stereotype.Service;

// 定时任务领域服务（对齐 NestJS job.service.ts）
// 调度机制对齐 NestJS：invoke_target 是 handler 注册表里的命名 key（非 Bean.method 反射），
// 各后端各自注册同名 handler，本端未注册的 handler 直接跳过交给实现了的后端。
// 到点的启用任务由 JobScheduler 每分钟 tick 抢分布式锁去重，全端只执行一次。
@Service
public class JobService {

  private static final Logger log = LoggerFactory.getLogger(JobService.class);
  private static final String LANG = "java";

  // handler 注册表：invoke_target(命名 key) -> 执行函数。各后端各自实现同名 handler，未注册的本端跳过
  private final Map<String, Runnable> handlers = new ConcurrentHashMap<>();

  private final JobMapper jobMapper;
  private final JobLogMapper jobLogMapper;
  private final RedisService redis;
  private final DistributedLock lock;
  private final TenantService tenantService;
  private final AppProperties props;

  public JobService(JobMapper jobMapper, JobLogMapper jobLogMapper, RedisService redis, DistributedLock lock, TenantService tenantService, AppProperties props) {
    this.jobMapper = jobMapper;
    this.jobLogMapper = jobLogMapper;
    this.redis = redis;
    this.lock = lock;
    this.tenantService = tenantService;
    this.props = props;
  }

  // 登记内置 demo handler（移植旧 JobService.ceshi，纯演示无副作用，对齐 NestJS onModuleInit）
  @PostConstruct
  public void registerBuiltinHandlers() {
    handlers.put("demo", () -> {
      log.info("[job] demo 定时任务执行 {}", LocalDateTime.now(ZoneOffset.UTC));
      try {
        Thread.sleep(10_000);
      } catch (InterruptedException e) {
        Thread.currentThread().interrupt();
      }
    });
  }

  // 注册 handler（供其它后端模块在启动时登记自有 handler）
  public void registerHandler(String key, Runnable handler) {
    handlers.put(key, handler);
  }

  public AppProperties appProps() {
    return props;
  }

  // ========== CRUD ==========

  // 新增任务（校验 invoke_target 已注册，对齐 addJob）
  public void addJob(Job job, String userName) {
    analysisInvokeTarget(job);
    job.setJobId(null);
    job.setCreateBy(userName);
    job.setUpdateBy(userName);
    jobMapper.insert(job);
  }

  // 编辑任务（校验 invoke_target 已注册，对齐 updataJob）
  public void updateJob(Job job, String userName) {
    analysisInvokeTarget(job);
    job.setUpdateBy(userName);
    job.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
    jobMapper.updateById(job);
  }

  // 分页查询任务列表（对齐 jobList，按 create_time 升序）
  public PageTable jobList(JobDto.ReqJobList query) {
    Page<Job> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<Job> result = jobMapper.selectPage(page, buildJobWrapper(query));
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 通过 id 查任务（对齐 oneJob）
  public Job oneJob(Integer jobId) {
    return jobMapper.selectById(jobId);
  }

  // 删除任务（批量 IN 一条 SQL，对齐 deleteJob）
  public void deleteJob(List<Integer> jobIdArr) {
    if (jobIdArr != null && !jobIdArr.isEmpty()) jobMapper.deleteByIds(jobIdArr);
  }

  // 更改任务状态（仅持久化，下一次 tick 自动按新状态调度，对齐 changeStatus）
  public void changeStatus(JobDto.ReqChangeStatus dto, String userName) {
    Job job = new Job();
    job.setJobId(dto.getJobId());
    job.setStatus(dto.getStatus());
    job.setUpdateBy(userName);
    job.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
    jobMapper.updateById(job);
  }

  // ========== 调度日志 ==========

  // 添加任务日志记录（对齐 addJobLog）
  public void addJobLog(JobLog jobLog) {
    jobLogMapper.insert(jobLog);
  }

  // 分页查询任务调度日志（对齐 jobLogList，结束日期含当天 +1 天）
  public PageTable jobLogList(JobDto.ReqJobLogList query) {
    Page<JobLog> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<JobLog> result = jobLogMapper.selectPage(page, buildJobLogWrapper(query));
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 导出用：取全部匹配的调度日志（不分页）
  public List<JobLog> jobLogListAll(JobDto.ReqJobLogList query) {
    return jobLogMapper.selectList(buildJobLogWrapper(query));
  }

  // 删除调度日志（批量 IN 一条 SQL，对齐 deleteJogLog）
  public void deleteJobLog(List<Integer> jobLogIdArr) {
    if (jobLogIdArr != null && !jobLogIdArr.isEmpty()) jobLogMapper.deleteByIds(jobLogIdArr);
  }

  // 清空调度日志（对齐 cleanJobLog）
  public void cleanJobLog() {
    jobLogMapper.delete(new QueryWrapper<>());
  }

  // ========== 调度执行 ==========

  // 取全部启用任务，调度器按 minute bucket + misfire 决定是否执行
  public List<Job> findEnabledJobs() {
    QueryWrapper<Job> qw = new QueryWrapper<>();
    qw.eq("status", "0");
    return jobMapper.selectList(qw);
  }

  // 本端是否注册了该任务的 handler（未注册交给实现了的后端）
  public boolean hasHandler(String invokeTarget) {
    return invokeTarget != null && handlers.containsKey(invokeTarget);
  }

  public Long getLastTickMinute(int jobId) {
    String raw = redis.get(SysRedisKeys.cronLastTickMinute(LANG, jobId));
    if (raw == null || raw.isEmpty()) return null;
    try { return Long.parseLong(raw); }
    catch (NumberFormatException e) { return null; }
  }

  public void setLastTickMinute(int jobId, long minute) {
    redis.set(SysRedisKeys.cronLastTickMinute(LANG, jobId), String.valueOf(minute));
  }

  public List<Long> dueMinuteBuckets(int jobId, String expr, long currentMinute, String misfirePolicy) {
    String expr6 = normalizeCron(expr);
    Long lastTickMinute = getLastTickMinute(jobId);
    long startMinute = lastTickMinute == null ? currentMinute : Math.max(lastTickMinute + 1, 0);
    List<Long> missed = new ArrayList<>();
    for (long bucket = startMinute; bucket < currentMinute; bucket++) {
      if (isDueAt(expr6, bucket * 60000 + 59_999)) missed.add(bucket);
    }
    boolean currentDue = isDueAt(expr6, currentMinute * 60000 + 59_999);
    if ("1".equals(misfirePolicy)) {
      if (currentDue) missed.add(currentMinute);
      return missed.stream().distinct().toList();
    }
    if ("2".equals(misfirePolicy)) {
      if (!missed.isEmpty()) return List.of(missed.get(missed.size() - 1));
      return currentDue ? List.of(currentMinute) : List.of();
    }
    return currentDue ? List.of(currentMinute) : List.of();
  }

  // 执行任务并写调度日志（抢到锁后调用，对齐 runJob）
  public boolean runJob(Job job) {
    Runnable handler = handlers.get(job.getInvokeTarget());
    if (handler == null) return false;
    JobLog jobLog = new JobLog();
    jobLog.setJobName(job.getJobName());
    jobLog.setJobGroup(job.getJobGroup());
    jobLog.setInvokeTarget(job.getInvokeTarget());
    jobLog.setCreateTime(LocalDateTime.now(ZoneOffset.UTC));
    Runnable execute = () -> {
      if ("1".equals(job.getTenantScope()) && props.isTenantEnable()) {
        List<Integer> tenantIds = tenantService.getTenantIdList();
        for (Integer tenantId : tenantIds) {
          TenantContext.runWithTenant(tenantId, () -> {
            handler.run();
            return null;
          });
        }
      } else if ("0".equals(job.getConcurrent())) {
        new Thread(() -> TenantContext.runIgnore(handler), "job-async-" + job.getJobId()).start();
      } else {
        TenantContext.runIgnore(handler);
      }
    };
    try {
      if ("1".equals(job.getTenantScope()) && props.isTenantEnable()) {
        execute.run();
      } else if ("1".equals(job.getConcurrent())) {
        // concurrent='1'=禁止并发：抢 runLock(qadmin:lock:cron:running:{jobId}) 防长任务跨分钟重入，抢不到跳过；执行完释放（对齐 NestJS runLock）
        String runLockKey = SysRedisKeys.cronRunLock(job.getJobId());
        boolean ran = lock.withLock(runLockKey, SysRedisKeys.CRON_RUN_LOCK_MS, execute);
        if (!ran) return false;
      } else {
        execute.run();
      }
      jobLog.setJobMessage("执行成功");
      jobLog.setStatus("0");
    } catch (Exception e) {
      // 执行失败打印完整堆栈
      log.error("[job] 任务执行失败 invokeTarget={}", job.getInvokeTarget(), e);
      jobLog.setJobMessage("执行失败了");
      jobLog.setExceptionInfo(e.getMessage() == null ? e.toString() : e.getMessage());
      jobLog.setStatus("1");
    }
    addJobLog(jobLog);
    return true;
  }

  // 直接执行一次（用户手动触发，不抢锁，对齐 once）
  public void once(Job job) {
    if (job == null) throw new ApiException("任务不存在");
    if (!handlers.containsKey(job.getInvokeTarget())) {
      throw new ApiException("该任务的 handler 未注册，无法执行");
    }
    if (!runJob(job)) throw new ApiException("任务仍在运行，已按禁止并发策略跳过");
  }

  // 校验 invoke_target 是已注册的 handler key（新增/编辑保存时校验，对齐 analysisinvokeTarget）
  private void analysisInvokeTarget(Job job) {
    if (!handlers.containsKey(job.getInvokeTarget())) {
      throw new ApiException("调用目标未注册: " + job.getInvokeTarget());
    }
  }

  // cron 归一化：Quartz 6/7 段去掉年段、'?' 换成 '*'，归一为 Spring CronExpression 的 6 段（秒 分 时 日 月 周）
  // 兼容 5 段（分 时 日 月 周）：前补 '0' 秒段
  String normalizeCron(String expr) {
    if (expr == null) return null;
    String[] parts = expr.trim().split("\\s+");
    String[] six;
    if (parts.length == 5) {
      six = new String[]{"0", parts[0], parts[1], parts[2], parts[3], parts[4]};
    } else if (parts.length == 6) {
      six = parts.clone();
    } else if (parts.length >= 7) {
      // 7 段含年，去掉年段取前 6 段
      six = new String[]{parts[0], parts[1], parts[2], parts[3], parts[4], parts[5]};
    } else {
      return null;
    }
    for (int i = 0; i < six.length; i++) {
      if ("?".equals(six[i])) six[i] = "*";
    }
    return String.join(" ", six);
  }

  // 标准 6 段表达式在当前分钟是否到点（北京时区，对齐 NestJS isDue）
  // 用本分钟开始前一刻作为基准，next() 取最近一次触发；落在本分钟区间即到点
  boolean isDue(String expr6) {
    if (expr6 == null) return false;
    try {
      CronExpression cron = CronExpression.parse(expr6);
      ZonedDateTime now = ZonedDateTime.now(TimeUtil.BIZ_ZONE);
      ZonedDateTime startOfMinute = now.withSecond(0).withNano(0);
      // 从本分钟开始前一纳秒求下一次触发，命中本分钟内任意秒即到点
      ZonedDateTime next = cron.next(startOfMinute.minusNanos(1));
      return next != null && !next.isBefore(startOfMinute) && next.isBefore(startOfMinute.plusMinutes(1));
    } catch (Exception e) {
      // cron 解析失败打印完整堆栈，跳过该任务
      log.error("[job] cron 解析失败 expr={}", expr6, e);
      return false;
    }
  }

  boolean isDueAt(String expr6, long atMs) {
    if (expr6 == null) return false;
    try {
      CronExpression cron = CronExpression.parse(expr6);
      ZonedDateTime startOfMinute = ZonedDateTime.ofInstant(java.time.Instant.ofEpochMilli(atMs - (atMs % 60000)), TimeUtil.BIZ_ZONE);
      ZonedDateTime next = cron.next(startOfMinute.minusNanos(1));
      return next != null && !next.isBefore(startOfMinute) && next.isBefore(startOfMinute.plusMinutes(1));
    } catch (Exception e) {
      log.error("[job] cron 解析失败 expr={}", expr6, e);
      return false;
    }
  }

  // ========== 内部工具 ==========

  private QueryWrapper<Job> buildJobWrapper(JobDto.ReqJobList query) {
    QueryWrapper<Job> qw = new QueryWrapper<>();
    if (query.getJobName() != null && !query.getJobName().isEmpty()) qw.like("job_name", query.getJobName());
    if (query.getJobGroup() != null && !query.getJobGroup().isEmpty()) qw.eq("job_group", query.getJobGroup());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    qw.orderByAsc("create_time");
    return qw;
  }

  private QueryWrapper<JobLog> buildJobLogWrapper(JobDto.ReqJobLogList query) {
    QueryWrapper<JobLog> qw = new QueryWrapper<>();
    if (query.getJobName() != null && !query.getJobName().isEmpty()) qw.like("job_name", query.getJobName());
    if (query.getJobGroup() != null && !query.getJobGroup().isEmpty()) qw.eq("job_group", query.getJobGroup());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    // 时间区间按业务时区→UTC 转换（右闭、单边可用、DST 安全，对齐 NestJS bizDateRangeWhere）
    com.qadmin.common.BizDateRange.apply(qw, "create_time", query.getBeginTime(), query.getEndTime());
    qw.orderByAsc("create_time");
    return qw;
  }
}

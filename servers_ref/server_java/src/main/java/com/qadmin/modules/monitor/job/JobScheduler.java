package com.qadmin.modules.monitor.job;

import java.time.Instant;
import java.util.List;

import com.qadmin.modules.monitor.job.entity.Job;
import com.qadmin.shared.DistributedLock;
import com.qadmin.shared.SysRedisKeys;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Component;

// 定时任务调度器（对齐 NestJS job.service.ts 的 setInterval 60s tick + 分布式锁去重）
// [人工决策-2026-06-14 04:46:46] 全端分布式锁调度：每分钟 tick 算 unixMinute=epochSecond/60，
// 到点的启用任务抢 cronLock(jobId, unixMinute) NX PX90s，全端(NestJS/Go/Rust/Python/PHP/Java)互斥，
// 某 job 的某一分钟只有一个后端执行；本端未注册该任务 handler 的直接跳过交给实现了的后端
@Component
public class JobScheduler {

  private static final Logger log = LoggerFactory.getLogger(JobScheduler.class);

  private final JobService jobService;
  private final DistributedLock lock;

  public JobScheduler(JobService jobService, DistributedLock lock) {
    this.jobService = jobService;
    this.lock = lock;
  }

  // 每分钟 tick：到点的启用任务抢分钟粒度锁，抢到才执行（对齐 NestJS tick）
  @Scheduled(fixedRate = 60000)
  public void tick() {
    if (jobService.appProps().isDisableCron()) return;
    long currentMinute = Instant.now().getEpochSecond() / 60;
    List<Job> jobs;
    try {
      jobs = jobService.findEnabledJobs();
    } catch (Exception e) {
      // 扫描失败打印完整堆栈，本轮跳过
      log.error("[job] tick 扫描到点任务失败", e);
      return;
    }
    for (Job job : jobs) {
      List<Long> dueBuckets = jobService.dueMinuteBuckets(job.getJobId(), job.getCronExpression(), currentMinute, job.getMisfirePolicy() == null ? "3" : job.getMisfirePolicy());
      if (dueBuckets.isEmpty()) continue;
      // 本端未注册该 handler，交给实现了的后端（不抢锁，避免抢到却无法执行）
      if (!jobService.hasHandler(job.getInvokeTarget())) continue;
      for (Long bucket : dueBuckets) {
        // 锁 key = qadmin:lock:cron:{jobId}:{unixMinute}，SET NX PX90s，不释放靠 TTL 过期保证本分钟唯一执行
        String key = SysRedisKeys.cronLock(String.valueOf(job.getJobId()), bucket);
        String token = lock.tryAcquire(key, SysRedisKeys.CRON_LOCK_MS);
        if (token == null) continue;
        try {
          jobService.runJob(job);
        } catch (Exception e) {
          // 单任务执行失败不影响同批其它任务
          log.error("[job] 任务执行失败 jobId={} invokeTarget={}", job.getJobId(), job.getInvokeTarget(), e);
        }
      }
      jobService.setLastTickMinute(job.getJobId(), currentMinute);
    }
  }
}

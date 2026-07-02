package com.qadmin.modules.monitor.server;

import java.time.Instant;

import com.qadmin.shared.DistributedLock;
import com.qadmin.shared.SysRedisKeys;
import jakarta.annotation.PostConstruct;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Component;

// 资源采集定时任务（表大小快照 6h、Redis 内存快照 30min）
// [人工决策-2026-06-14 04:46:46] 全端分布式锁调度：每分钟 tick 算 unixMinute=epochSecond/60，
// 到达节拍边界才抢 cronLock(jobId, unixMinute) NX PX90s，全端(NestJS/Go/Rust/Python/PHP/Java)互斥，
// 某 job 的某一分钟只有一个后端执行，避免重复写快照
@Component
public class ResourceCollectJob {

  private static final Logger log = LoggerFactory.getLogger(ResourceCollectJob.class);

  // 表大小 6 小时一次（360 分钟），Redis 内存 30 分钟一次
  private static final long TABLE_SIZE_CADENCE_MIN = 360L;
  private static final long REDIS_MEMORY_CADENCE_MIN = 30L;

  private static final String JOB_TABLE_SIZE = "monitor.collectTableSizes";
  private static final String JOB_REDIS_MEMORY = "monitor.collectRedisMemory";

  private final MonitorService monitorService;
  private final DistributedLock lock;

  public ResourceCollectJob(MonitorService monitorService, DistributedLock lock) {
    this.monitorService = monitorService;
    this.lock = lock;
  }

  // 启动后冷启动若无 Redis 内存快照则采一次（对齐 Go/Rust WarmRedisMemorySnapshot）
  @PostConstruct
  public void warm() {
    try {
      monitorService.warmRedisMemorySnapshot();
    } catch (Exception e) {
      log.warn("[monitor] 冷启动采集 Redis 内存快照失败", e);
    }
  }

  // 每分钟 tick：到节拍边界则抢锁执行，全端互斥
  @Scheduled(fixedRate = 60000)
  public void tick() {
    if (monitorService.getAppProperties().isDisableCron()) return;
    long unixMinute = Instant.now().getEpochSecond() / 60;

    if (unixMinute % TABLE_SIZE_CADENCE_MIN == 0) {
      runWithCronLock(JOB_TABLE_SIZE, unixMinute, monitorService::collectTableSizes);
    }
    if (unixMinute % REDIS_MEMORY_CADENCE_MIN == 0) {
      runWithCronLock(JOB_REDIS_MEMORY, unixMinute, monitorService::sampleRedisMemorySnapshot);
    }
  }

  // 抢分钟粒度锁，抢到才执行；抢不到说明其它后端已执行该分钟
  private void runWithCronLock(String jobId, long unixMinute, Runnable task) {
    String key = SysRedisKeys.cronLock(jobId, unixMinute);
    String token = lock.tryAcquire(key, SysRedisKeys.CRON_LOCK_MS);
    if (token == null) return;
    try {
      task.run();
    } catch (Exception e) {
      log.error("[monitor] 资源采集执行失败 job={}", jobId, e);
    }
    // 锁不释放：让其在 PX90s 后自然过期，保证本分钟内不再被其它实例重复执行
  }
}

package com.qadmin.modules.infra.api_log;

import java.time.Instant;
import java.time.LocalDateTime;
import java.time.ZoneOffset;

import com.qadmin.common.TimeUtil;
import com.qadmin.modules.system.config.ConfigService;
import com.qadmin.shared.DistributedLock;
import com.qadmin.shared.SysRedisKeys;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Component;

// API 日志定时清理（对齐 NestJS ApiLogCleanupJob）。按保留天数删过期访问/错误日志，防表无限增长。
// 每分钟 tick，到达业务时区 02:00 那一分钟抢分布式锁执行，全端互斥。
@Component
public class ApiLogCleanupJob {

  private static final Logger log = LoggerFactory.getLogger(ApiLogCleanupJob.class);

  // 触发时刻：业务时区每天 02:00
  private static final int TRIGGER_HOUR = 2;
  private static final int TRIGGER_MINUTE = 0;

  private static final String JOB_ID = "apiLogCleanup";
  // 保留天数配置 key（对齐 NestJS env API_ACCESS_LOG_RETENTION_DAYS / API_ERROR_LOG_RETENTION_DAYS）
  private static final String CFG_ACCESS_DAYS = "api-access-log-retention-days";
  private static final String CFG_ERROR_DAYS = "api-error-log-retention-days";
  // 配置缺失时的默认保留天数（对齐 NestJS env 默认值；外部配置边界允许兜底）
  private static final int DEFAULT_ACCESS_DAYS = 7;
  private static final int DEFAULT_ERROR_DAYS = 30;

  private final ApiLogService apiLogService;
  private final ConfigService configService;
  private final DistributedLock lock;

  public ApiLogCleanupJob(ApiLogService apiLogService, ConfigService configService, DistributedLock lock) {
    this.apiLogService = apiLogService;
    this.configService = configService;
    this.lock = lock;
  }

  // 每分钟 tick：到业务时区 02:00 则抢锁执行，全端互斥
  @Scheduled(fixedRate = 60000)
  public void tick() {
    if (configService.getAppProperties().isDisableCron()) return;
    java.time.LocalDateTime bizNow = java.time.LocalDateTime.now(TimeUtil.BIZ_ZONE);
    if (bizNow.getHour() != TRIGGER_HOUR || bizNow.getMinute() != TRIGGER_MINUTE) return;

    String token = lock.tryAcquire(SysRedisKeys.LOCK_API_LOG_CLEANUP, SysRedisKeys.LOCK_API_LOG_CLEANUP_MS);
    if (token == null) return;
    // 锁不释放：让其在 PX90s 后自然过期，保证本分钟内不再被其它实例重复执行
    try {
      handle();
    } catch (Exception e) {
      log.error("[apiLogCleanup] 清理失败", e);
    }
  }

  // 删除超过保留天数的访问/错误日志（保留天数 <=0 时关闭对应清理）
  private void handle() {
    int accessDays = retentionDays(CFG_ACCESS_DAYS, DEFAULT_ACCESS_DAYS);
    int errorDays = retentionDays(CFG_ERROR_DAYS, DEFAULT_ERROR_DAYS);
    log.debug("[apiLogCleanup] start accessDays={} errorDays={}", accessDays, errorDays);
    if (accessDays > 0) {
      int deleted = apiLogService.cleanAccessBefore(daysAgo(accessDays));
      log.info("[apiLogCleanup] access deleted={}", deleted);
    }
    if (errorDays > 0) {
      int deleted = apiLogService.cleanErrorBefore(daysAgo(errorDays));
      log.info("[apiLogCleanup] error deleted={}", deleted);
    }
  }

  // 读保留天数配置，缺失/非法时用默认值（外部配置边界允许兜底，对齐 NestJS env 默认）
  private int retentionDays(String configKey, int defaultDays) {
    String v = configService.lazyFindByConfigKey(configKey);
    if (v == null || v.isBlank()) return defaultDays;
    try {
      return Integer.parseInt(v.trim());
    } catch (NumberFormatException e) {
      log.warn("[apiLogCleanup] 配置 {} 非法值={}，用默认 {}", configKey, v, defaultDays);
      return defaultDays;
    }
  }

  // 当前 UTC 时间往前 n 天
  private LocalDateTime daysAgo(int days) {
    return LocalDateTime.now(ZoneOffset.UTC).minusDays(days);
  }
}

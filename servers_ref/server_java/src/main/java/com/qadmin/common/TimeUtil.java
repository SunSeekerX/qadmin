package com.qadmin.common;

import java.time.ZoneId;

// 业务时区单一入口（BIZ_TIMEZONE 环境变量，默认 Asia/Shanghai）；DB 恒 UTC，仅 cron 触发判定/导出显示用此区。对齐 NestJS env.bizTimezone
public final class TimeUtil {
  private TimeUtil() {}

  public static final ZoneId BIZ_ZONE = ZoneId.of(
      System.getenv("BIZ_TIMEZONE") != null ? System.getenv("BIZ_TIMEZONE") : "Asia/Shanghai");
}

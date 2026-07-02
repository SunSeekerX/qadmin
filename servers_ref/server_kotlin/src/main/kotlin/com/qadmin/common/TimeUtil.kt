package com.qadmin.common

import java.time.LocalDate
import java.time.LocalDateTime
import java.time.ZoneId
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter

// 业务时区单一入口（BIZ_TIMEZONE 环境变量，默认 Asia/Shanghai）；DB 恒 UTC，仅 cron 触发判定/导出显示/日界换算用此区。对齐 NestJS env.bizTimezone
object TimeUtil {
  val BIZ_ZONE: ZoneId = ZoneId.of(System.getenv("BIZ_TIMEZONE") ?: "Asia/Shanghai")

  private val UTC_FMT: DateTimeFormatter = DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss")

  // 业务时区「日期」当日 00:00 → UTC 墙钟字符串（日期范围下界）。对齐 NestJS bizDateRangeToUtc 的 begin
  fun bizDayStartUtc(date: String): String = dateToBizMidnightUtc(date, 0)

  // 业务时区「日期」次日 00:00 → UTC 墙钟字符串（日期范围上界，左闭右开）。对齐 NestJS bizDateRangeToUtc 的 end
  // 用 atStartOfDay(BIZ_ZONE) 按目标日实际偏移解释，DST 安全（不会因 +1d 在 DST 区产生 24h 偏移）
  fun bizNextDayStartUtc(date: String): String = dateToBizMidnightUtc(date, 1)

  // date 取前 10 位日期部分（容忍 "yyyy-MM-dd" 或 "yyyy-MM-dd HH:mm:ss"），按业务时区解释为该日 00:00 再转 UTC
  private fun dateToBizMidnightUtc(date: String, plusDays: Long): String {
    val localDate = LocalDate.parse(date.trim().take(10))
    return localDate.plusDays(plusDays).atStartOfDay(BIZ_ZONE)
      .withZoneSameInstant(ZoneOffset.UTC).format(UTC_FMT)
  }

  // 业务时区「时刻」字符串(yyyy-MM-dd HH:mm:ss) → UTC LocalDateTime（绝对时刻入库）。对齐 NestJS parseBizTime
  fun bizStringToUtc(s: String): LocalDateTime {
    val local = LocalDateTime.parse(s.trim().replace('T', ' ').take(19), UTC_FMT)
    return local.atZone(BIZ_ZONE).withZoneSameInstant(ZoneOffset.UTC).toLocalDateTime()
  }
}

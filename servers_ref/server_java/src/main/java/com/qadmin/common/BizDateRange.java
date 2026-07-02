package com.qadmin.common;

import java.time.LocalDate;
import java.time.LocalDateTime;
import java.time.ZonedDateTime;
import java.time.format.DateTimeFormatter;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;

// 业务时区「日期范围」→ UTC 转换并施加到 QueryWrapper（对齐 NestJS env.ts bizDateRangeWhere）
// 纯日期(len<=10)查整天、datetime 精确、begin/end 各自可选、右闭区间、DST 安全；非法格式与缺失同等跳过该端
public final class BizDateRange {
  private BizDateRange() {}

  private static final DateTimeFormatter OUT = DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss");

  // 业务时区时间串 → UTC「起点」串：纯日期→当天 00:00:00、datetime→原样；非法格式返回 null
  public static String beginToUtc(String s) {
    LocalDateTime local = parse(s, false);
    if (local == null) return null;
    return toUtc(local);
  }

  // 业务时区时间串 → UTC「闭区间终点」串：纯日期→当天 23:59:59、datetime→原样；非法格式返回 null
  public static String endInclusiveToUtc(String s) {
    LocalDateTime local = parse(s, true);
    if (local == null) return null;
    return toUtc(local);
  }

  // 按 NestJS bizDateRangeWhere 语义把日期区间施加到 QueryWrapper 指定列：begin/end 各自可选、右闭、跳过非法
  public static void apply(QueryWrapper<?> qw, String column, String begin, String end) {
    String lo = begin != null && !begin.isEmpty() ? beginToUtc(begin) : null;
    String hi = end != null && !end.isEmpty() ? endInclusiveToUtc(end) : null;
    if (lo != null && hi != null) qw.between(column, lo, hi);
    else if (lo != null) qw.ge(column, lo);
    else if (hi != null) qw.le(column, hi);
  }

  // 解析业务时区时间串：纯日期(len<=10)按整天起点/终点，datetime 原样；非法返回 null
  private static LocalDateTime parse(String s, boolean endOfDayForDateOnly) {
    if (s == null) return null;
    String trimmed = s.trim();
    if (trimmed.isEmpty()) return null;
    try {
      if (trimmed.length() <= 10) {
        LocalDate date = LocalDate.parse(trimmed);
        return endOfDayForDateOnly ? date.atTime(23, 59, 59) : date.atStartOfDay();
      }
      return LocalDateTime.parse(trimmed.replace(' ', 'T'));
    } catch (Exception e) {
      return null;
    }
  }

  // 业务时区墙钟 → UTC 墙钟串（DST 安全：按 BIZ_ZONE 解释本地时刻再转 UTC）
  private static String toUtc(LocalDateTime local) {
    ZonedDateTime biz = local.atZone(TimeUtil.BIZ_ZONE);
    return biz.withZoneSameInstant(java.time.ZoneOffset.UTC).toLocalDateTime().format(OUT);
  }
}

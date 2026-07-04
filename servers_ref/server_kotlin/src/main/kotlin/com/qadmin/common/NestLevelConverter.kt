package com.qadmin.common

import ch.qos.logback.classic.Level
import ch.qos.logback.classic.pattern.ClassicConverter
import ch.qos.logback.classic.spi.ILoggingEvent

// 日志级别映射对齐 llysc/NestJS（server_go nest_encoder.go / server_rust pretty_log.rs 同款）：
// INFO→"  LOG"，5 字符右对齐；由 logback-spring.xml 的 %nestLevel 引用
class NestLevelConverter : ClassicConverter() {
  override fun convert(event: ILoggingEvent): String = when (event.level.toInt()) {
    Level.TRACE_INT -> "TRACE"
    Level.DEBUG_INT -> "DEBUG"
    Level.INFO_INT -> "  LOG"
    Level.WARN_INT -> " WARN"
    Level.ERROR_INT -> "ERROR"
    else -> String.format("%5s", event.level.toString())
  }
}

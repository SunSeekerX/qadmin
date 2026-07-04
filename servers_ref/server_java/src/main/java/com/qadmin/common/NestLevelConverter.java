package com.qadmin.common;

import ch.qos.logback.classic.Level;
import ch.qos.logback.classic.pattern.ClassicConverter;
import ch.qos.logback.classic.spi.ILoggingEvent;

// 日志级别映射对齐 llysc/NestJS（server_go nest_encoder.go / server_rust pretty_log.rs 同款）：
// INFO→"  LOG"，5 字符右对齐；由 logback-spring.xml 的 %nestLevel 引用
public class NestLevelConverter extends ClassicConverter {
  @Override
  public String convert(ILoggingEvent event) {
    switch (event.getLevel().toInt()) {
      case Level.TRACE_INT: return "TRACE";
      case Level.DEBUG_INT: return "DEBUG";
      case Level.INFO_INT: return "  LOG";
      case Level.WARN_INT: return " WARN";
      case Level.ERROR_INT: return "ERROR";
      default: return String.format("%5s", event.getLevel());
    }
  }
}

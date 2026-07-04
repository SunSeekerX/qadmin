// 统一日志实现：格式对齐 llysc/NestJS（参照 server_go pkg/logger/nest_encoder.go、server_rust pretty_log.rs）
// 行格式: [C] PID  - YYYY/MM/DD HH:mm:ss  LEVEL [ctx] message
// 时间为业务时区墙钟（g_env.biz_timezone，默认 Asia/Shanghai）
#include "common/log.h"
#include "common/env.h"
#include "common/time_util.h"

#include <stdarg.h>
#include <stdio.h>
#include <unistd.h>

// LEVEL 5 字符右对齐（info 显示 "  LOG"，对齐 NestJS ConsoleLogger）
static const char *level_str(log_level_t level) {
  switch (level) {
    case LOG_LEVEL_DEBUG: return "DEBUG";
    case LOG_LEVEL_INFO: return "  LOG";
    case LOG_LEVEL_WARN: return " WARN";
    case LOG_LEVEL_ERROR: return "ERROR";
  }
  return "  LOG";
}

void qlog(log_level_t level, const char *ctx, const char *fmt, ...) {
  // PID 进程内不变，首次取用后缓存
  static pid_t pid = 0;
  if (pid == 0) pid = getpid();

  // env.c 加载配置报错早于 g_env.biz_timezone 赋值，NULL 兜底默认时区
  const char *loc_tz = g_env.biz_timezone ? g_env.biz_timezone : "Asia/Shanghai";
  char ts[32];
  biz_now_strftime(loc_tz, "%Y/%m/%d %H:%M:%S", ts, sizeof(ts));

  // WARN 及以上写 stderr，其余写 stdout（容器 entrypoint tee 分流）
  FILE *out = level >= LOG_LEVEL_WARN ? stderr : stdout;
  fprintf(out, "[C] %d  - %s  %s [%s] ", (int)pid, ts, level_str(level), ctx);
  va_list ap;
  va_start(ap, fmt);
  vfprintf(out, fmt, ap);
  va_end(ap);
  fputc('\n', out);
  fflush(out);
}

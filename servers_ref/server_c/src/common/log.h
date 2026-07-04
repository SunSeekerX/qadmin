// 统一日志工具：行格式对齐 llysc/NestJS（参照 server_go pkg/logger/nest_encoder.go、server_rust pretty_log.rs）
// [C] PID  - YYYY/MM/DD HH:mm:ss  LEVEL [ctx] message（纯文本无 ANSI 颜色）
// WARN 及以上写 stderr，其余写 stdout（容器 entrypoint tee 分流 app.log/err.log）
#ifndef QADMIN_LOG_H
#define QADMIN_LOG_H

typedef enum {
  LOG_LEVEL_DEBUG,
  LOG_LEVEL_INFO,
  LOG_LEVEL_WARN,
  LOG_LEVEL_ERROR
} log_level_t;

// 打一条日志：ctx 渲染为 [ctx] 段；fmt 不带结尾 \n（qlog 内部恒补 \n 并 fflush）
void qlog(log_level_t level, const char *ctx, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

#define log_debug(ctx, ...) qlog(LOG_LEVEL_DEBUG, ctx, __VA_ARGS__)
#define log_info(ctx, ...) qlog(LOG_LEVEL_INFO, ctx, __VA_ARGS__)
#define log_warn(ctx, ...) qlog(LOG_LEVEL_WARN, ctx, __VA_ARGS__)
#define log_error(ctx, ...) qlog(LOG_LEVEL_ERROR, ctx, __VA_ARGS__)

#endif

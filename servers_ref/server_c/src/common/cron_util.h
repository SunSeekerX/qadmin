// 手写 5 段 cron 匹配（分钟粒度），逐字对齐 NestJS isDueAt / Go cron_match.go
// Quartz 6/7 段去秒段取标准 5 段；'?' 换 '*'；dom 与 dow 都受限时取并集（Vixie cron）
#ifndef QADMIN_CRON_UTIL_H
#define QADMIN_CRON_UTIL_H

#include <time.h>

// 归一化到标准 5 段：6/7 段去掉首段(秒)，'?' → '*'。写入 out（调用方提供足够大缓冲）
void cron_normalize(const char *expr, char *out, int out_size);

// 标准 5 段表达式在给定 UTC 时刻 t（按业务时区墙钟换算）是否到点（分钟粒度）
// loc_tz 为 IANA 时区名（如 "Asia/Shanghai"）；NULL/空串按 UTC
int cron_matches_minute(const char *expr5, time_t t, const char *loc_tz);

#endif

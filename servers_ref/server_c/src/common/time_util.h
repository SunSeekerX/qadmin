// 业务时区「日期范围」→ UTC 串转换，对齐 NestJS bizDateRangeWhere / Go BizBeginToUtc/BizEndExclusiveToUtc
// 进程恒 UTC，业务时区只在「日界判定」体现：前端传业务时区墙钟串，DB 存 UTC，筛选前需转 UTC
#ifndef QADMIN_TIME_UTIL_H
#define QADMIN_TIME_UTIL_H

#include <stdbool.h>
#include <pthread.h>

// 业务时区时间串 → UTC「起点」串(YYYY-MM-DD HH:mm:ss)：
// 纯日期(len<=10)→当天 00:00:00、datetime→原样，解析失败/空串返回 false（站点不写该条件）
// out 缓冲至少 20 字节。loc_tz 传 g_env.biz_timezone
bool biz_begin_to_utc(const char *s, const char *loc_tz, char *out, int out_size);

// 业务时区时间串 → UTC「闭区间终点」串：
// 纯日期(len<=10)→当天 23:59:59、datetime→原样，配 <= 右闭；解析失败/空串返回 false
bool biz_end_inclusive_to_utc(const char *s, const char *loc_tz, char *out, int out_size);

// 当前业务时区墙钟时间按 fmt 格式化（进程恒 UTC，内部临时切 TZ）。
// 用于业务日界目录（上传 yyyy/MM/dd）等，对齐 NestJS DateTime.now().toFormat
void biz_now_strftime(const char *loc_tz, const char *fmt, char *out, int out_size);

// 全局 TZ 切换锁：TZ/tzset 是进程级状态，所有临时切时区的模块必须共用同一把锁，
// 否则不同模块各持各的锁仍会互相污染全进程时区。
pthread_mutex_t *biz_tz_lock(void);

#endif

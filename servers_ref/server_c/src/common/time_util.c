// 业务时区「日期范围」→ UTC 串实现。进程恒 UTC，转换时在锁内临时切 TZ=业务时区用 mktime 反算
#include "common/time_util.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static pthread_mutex_t g_tz_lock = PTHREAD_MUTEX_INITIALIZER;

pthread_mutex_t *biz_tz_lock(void) {
  return &g_tz_lock;
}

// 解析业务时区墙钟串(YYYY-MM-DD[ HH:mm:ss]) → UTC time_t。
// is_end 且为纯日期时取当天 23:59:59；纯日期非 end 取 00:00:00；带时间则原样。解析失败返回 false
static bool parse_biz_to_utc_t(const char *s, const char *loc_tz, bool is_end, time_t *out_t) {
  if (s == NULL) return false;
  // 跳过首尾空白
  while (*s == ' ' || *s == '\t') s++;
  int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;
  int n = sscanf(s, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &se);
  if (n < 3) return false;  // 至少要有日期
  bool date_only = (n == 3);
  if (date_only) {
    h = is_end ? 23 : 0;
    mi = is_end ? 59 : 0;
    se = is_end ? 59 : 0;
  }
  if (y < 1900 || mo < 1 || mo > 12 || d < 1 || d > 31) return false;

  struct tm tm_biz = { 0 };
  tm_biz.tm_year = y - 1900;
  tm_biz.tm_mon = mo - 1;
  tm_biz.tm_mday = d;
  tm_biz.tm_hour = h;
  tm_biz.tm_min = mi;
  tm_biz.tm_sec = se;
  tm_biz.tm_isdst = -1;  // 让 mktime 按 TZ 规则判定 DST

  // 在锁内临时切到业务时区，mktime 把「业务时区墙钟」解释为 UTC time_t
  pthread_mutex_lock(&g_tz_lock);
  char saved[128];
  saved[0] = '\0';
  char *prev = getenv("TZ");
  if (prev) snprintf(saved, sizeof(saved), "%s", prev);
  if (loc_tz && loc_tz[0]) setenv("TZ", loc_tz, 1);
  else setenv("TZ", "UTC", 1);
  tzset();
  time_t t = mktime(&tm_biz);
  if (saved[0]) setenv("TZ", saved, 1);
  else setenv("TZ", "UTC", 1);
  tzset();
  pthread_mutex_unlock(&g_tz_lock);

  if (t == (time_t)-1) return false;
  *out_t = t;
  return true;
}

// time_t(UTC) → "YYYY-MM-DD HH:mm:ss"
static void fmt_utc(time_t t, char *out, int out_size) {
  struct tm g;
  gmtime_r(&t, &g);
  strftime(out, out_size, "%Y-%m-%d %H:%M:%S", &g);
}

bool biz_begin_to_utc(const char *s, const char *loc_tz, char *out, int out_size) {
  if (s == NULL || s[0] == '\0') return false;
  time_t t;
  if (!parse_biz_to_utc_t(s, loc_tz, false, &t)) return false;
  fmt_utc(t, out, out_size);
  return true;
}

bool biz_end_inclusive_to_utc(const char *s, const char *loc_tz, char *out, int out_size) {
  if (s == NULL || s[0] == '\0') return false;
  time_t t;
  if (!parse_biz_to_utc_t(s, loc_tz, true, &t)) return false;
  fmt_utc(t, out, out_size);
  return true;
}

void biz_now_strftime(const char *loc_tz, const char *fmt, char *out, int out_size) {
  time_t t = time(NULL);
  struct tm lt;
  // 在锁内临时切到业务时区取墙钟（进程恒 UTC，对齐 NestJS DateTime.now() 业务时区日界）
  pthread_mutex_lock(&g_tz_lock);
  char saved[128];
  saved[0] = '\0';
  char *prev = getenv("TZ");
  if (prev) snprintf(saved, sizeof(saved), "%s", prev);
  if (loc_tz && loc_tz[0]) setenv("TZ", loc_tz, 1);
  else setenv("TZ", "UTC", 1);
  tzset();
  localtime_r(&t, &lt);
  if (saved[0]) setenv("TZ", saved, 1);
  else setenv("TZ", "UTC", 1);
  tzset();
  pthread_mutex_unlock(&g_tz_lock);
  strftime(out, out_size, fmt, &lt);
}

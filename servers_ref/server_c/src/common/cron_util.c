// 手写 5 段 cron 匹配实现（分钟粒度），逐字对齐 NestJS isDueAt / Go cron_match.go
// 字段：分 时 日 月 周；支持 * / a / a-b / *​/n / a-b/n / 逗号列表
// dom 与 dow 都受限时取并集，否则取交集（Vixie cron 标准）
#include "common/cron_util.h"
#include "common/time_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void cron_normalize(const char *expr, char *out, int out_size) {
  // 复制并按空白切分
  char tmp[512];
  snprintf(tmp, sizeof(tmp), "%s", expr ? expr : "");
  char *parts[16];
  int n = 0;
  char *save = NULL;
  for (char *tok = strtok_r(tmp, " \t\r\n", &save); tok && n < 16; tok = strtok_r(NULL, " \t\r\n", &save)) {
    parts[n++] = tok;
  }
  // 6/7 段去秒段取 [1..5]，否则原样取前 5（不足则取全部）
  int start = (n >= 6) ? 1 : 0;
  int take = 5;
  int off = 0;
  out[0] = '\0';
  for (int i = 0; i < take && (start + i) < n; i++) {
    const char *p = parts[start + i];
    const char *w = (strcmp(p, "?") == 0) ? "*" : p;
    off += snprintf(out + off, out_size - off, "%s%s", i ? " " : "", w);
  }
}

// 单段范围匹配：part 形如 * / a / a-b / */n / a-b/n / a/n（单值带步长）
static int match_range(const char *part, int value, int min, int max) {
  int step = 1;
  char range_part[64];
  const char *slash = strchr(part, '/');
  if (slash) {
    int s = atoi(slash + 1);
    if (s <= 0) return 0;
    step = s;
    int len = (int)(slash - part);
    if (len >= (int)sizeof(range_part)) len = (int)sizeof(range_part) - 1;
    memcpy(range_part, part, len);
    range_part[len] = '\0';
  } else {
    snprintf(range_part, sizeof(range_part), "%s", part);
  }
  int lo = min, hi = max;
  const char *dash = strchr(range_part, '-');
  if (strcmp(range_part, "*") == 0) {
    // */n：全域按步长
  } else if (dash) {
    int a = atoi(range_part);
    int b = atoi(dash + 1);
    lo = a;
    hi = b;
  } else {
    int v = atoi(range_part);
    // 单值无步长精确匹配；带步长(如 5/15)从 v 起按步长到 max
    if (step == 1) return v == value;
    lo = v;
  }
  if (value < lo || value > hi) return 0;
  return (value - lo) % step == 0;
}

// 字段匹配：* 直放行，否则按逗号列表逐段
static int match_field(const char *field, int value, int min, int max) {
  if (strcmp(field, "*") == 0) return 1;
  char buf[128];
  snprintf(buf, sizeof(buf), "%s", field);
  char *save = NULL;
  for (char *tok = strtok_r(buf, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
    if (match_range(tok, value, min, max)) return 1;
  }
  return 0;
}

// 周几匹配：7 与 0 都表示周日（tm_wday 范围 0-6，Sunday=0）
static int match_dow(const char *field, int dow) {
  if (strcmp(field, "*") == 0) return 1;
  if (match_field(field, dow, 0, 7)) return 1;
  return dow == 0 && match_field(field, 7, 0, 7);
}

// 把 UTC time_t 按业务时区换算成墙钟 struct tm（TZ 切换在锁内，串行化避免污染并发线程）
static void wallclock_in_tz(time_t t, const char *loc_tz, struct tm *out) {
  pthread_mutex_lock(biz_tz_lock());
  char *prev = getenv("TZ");
  char saved[128];
  saved[0] = '\0';
  if (prev) snprintf(saved, sizeof(saved), "%s", prev);
  if (loc_tz && loc_tz[0]) setenv("TZ", loc_tz, 1);
  else setenv("TZ", "UTC", 1);
  tzset();
  localtime_r(&t, out);
  // 还原（其它线程恒用 gmtime_r 不受 TZ 影响，这里仅维持进程 TZ=UTC 不变式）
  if (saved[0]) setenv("TZ", saved, 1);
  else setenv("TZ", "UTC", 1);
  tzset();
  pthread_mutex_unlock(biz_tz_lock());
}

int cron_matches_minute(const char *expr5, time_t t, const char *loc_tz) {
  char fields[5][128];
  int nf = 0;
  char buf[512];
  snprintf(buf, sizeof(buf), "%s", expr5 ? expr5 : "");
  char *save = NULL;
  for (char *tok = strtok_r(buf, " ", &save); tok && nf < 5; tok = strtok_r(NULL, " ", &save)) {
    snprintf(fields[nf], sizeof(fields[nf]), "%s", tok);
    nf++;
  }
  if (nf != 5) return 0;

  struct tm lt;
  wallclock_in_tz(t, loc_tz, &lt);

  if (!match_field(fields[0], lt.tm_min, 0, 59)) return 0;
  if (!match_field(fields[1], lt.tm_hour, 0, 23)) return 0;
  if (!match_field(fields[3], lt.tm_mon + 1, 1, 12)) return 0;
  const char *dom_field = fields[2];
  const char *dow_field = fields[4];
  int dom_ok = match_field(dom_field, lt.tm_mday, 1, 31);
  int dow_ok = match_dow(dow_field, lt.tm_wday);
  // dom 与 dow 都受限时取并集；否则取交集
  if (strcmp(dom_field, "*") != 0 && strcmp(dow_field, "*") != 0) return dom_ok || dow_ok;
  return dom_ok && dow_ok;
}

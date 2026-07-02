// monitor 服务器资源端点 GET /monitor/server（cpu/mem/sys/sysFiles/node）
// 逐字对齐 NestJS mon_server.service.ts + mon_server.controller.ts；/proc 读取对齐 server_go monitor_service_linux.go
//   cpu: 容器内优先 cgroup v2 配额视角(两次采样 cpu.stat 求差), 降级整机(两次读 /proc/stat)
//   mem: 容器内优先 cgroup v2(used 扣 inactive_file 对齐 docker stats), 降级 /proc/meminfo
//   sys: hostname / uname / 本机 IP
//   sysFiles: /proc/mounts 按设备聚合取最贴近根挂载点 + statvfs；len==0 兜底根分区
//   node: 进程 uptime / 版本 / cwd / loadavg
// 路由经 register_server_routes 统一接入 router.c（内部跑 auth_guard + monitor:server:query）
#include "handlers.h"
#include "common/authz.h"
#include "modules/monitor/mon_server.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sys/utsname.h>
#include <sys/statvfs.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <arpa/inet.h>

// 进程启动时刻（构造期记录，node uptime 用，对齐 process.uptime）
static time_t g_proc_start;
__attribute__((constructor)) static void record_start(void) { g_proc_start = time(NULL); }

// ===== 文件读取助手 =====

// 读整个文件到 buf（最多 size-1 字节，NUL 收尾）。成功返回读取字节数，失败返回 -1
static long read_file(const char *path, char *buf, size_t size) {
  FILE *f = fopen(path, "r");
  if (!f) return -1;
  size_t n = fread(buf, 1, size - 1, f);
  fclose(f);
  buf[n] = '\0';
  return (long)n;
}

// 取一行中冒号/空格后的数值（/proc/meminfo、cgroup stat 等）。命中返回 true
static bool match_kv_num(const char *text, const char *key, unsigned long long *out) {
  const char *p = strstr(text, key);
  if (!p) return false;
  p += strlen(key);
  while (*p == ' ' || *p == '\t') p++;
  *out = strtoull(p, NULL, 10);
  return true;
}

// ===== CPU =====

// 读 cgroup v2 配额核数。cpu.max 不可读返回 -1（非容器/非 Linux）
static double read_cgroup_cpu_quota(void) {
  char buf[128];
  if (read_file("/sys/fs/cgroup/cpu.max", buf, sizeof(buf)) < 0) return -1;
  char quota[32], period[32];
  if (sscanf(buf, "%31s %31s", quota, period) != 2) return -1;
  if (strcmp(quota, "max") == 0) return (double)sysconf(_SC_NPROCESSORS_ONLN);
  double q = atof(quota), p = atof(period);
  if (p <= 0) return -1;
  return q / p;
}

// 读 cgroup v2 累计 user/system CPU 微秒。成功返回 true
static bool read_cgroup_cpu_stat(unsigned long long *user_usec, unsigned long long *system_usec) {
  char buf[512];
  if (read_file("/sys/fs/cgroup/cpu.stat", buf, sizeof(buf)) < 0) return false;
  bool u = match_kv_num(buf, "user_usec", user_usec);
  bool s = match_kv_num(buf, "system_usec", system_usec);
  return u && s;
}

// 读 /proc/stat 第一行累计 jiffies。user=user+nice，sys=system，idle=idle+iowait，total=全部
static void read_proc_stat(unsigned long long *user, unsigned long long *sys,
                           unsigned long long *idle, unsigned long long *total) {
  char buf[512];
  *user = *sys = *idle = *total = 0;
  if (read_file("/proc/stat", buf, sizeof(buf)) < 0) { *total = 1; return; }
  unsigned long long v[10] = { 0 };
  int n = sscanf(buf, "cpu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu",
                 &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9]);
  if (n < 4) { *total = 1; return; }
  for (int i = 0; i < n; i++) *total += v[i];
  *user = v[0] + v[1];
  *sys = v[2];
  *idle = v[3] + (n > 4 ? v[4] : 0);
}

// 读 CPU 型号（/proc/cpuinfo model name），缺失 "Unknown"
static void read_cpu_brand(char *out, int size) {
  char buf[8192];
  snprintf(out, size, "Unknown");
  if (read_file("/proc/cpuinfo", buf, sizeof(buf)) < 0) return;
  const char *p = strstr(buf, "model name");
  if (!p) return;
  p = strchr(p, ':');
  if (!p) return;
  p++;
  while (*p == ' ' || *p == '\t') p++;
  int i = 0;
  while (p[i] && p[i] != '\n' && i < size - 1) { out[i] = p[i]; i++; }
  out[i] = '\0';
}

static double clamp_pct(double v) { return v < 0 ? 0 : (v > 100 ? 100 : v); }

static cJSON *build_cpu(void) {
  char brand[256];
  read_cpu_brand(brand, sizeof(brand));

  double cores = read_cgroup_cpu_quota();
  cJSON *o = cJSON_CreateObject();
  if (cores > 0) {
    // 容器视角：两次采样 cgroup cpu.stat 求差（200ms 窗口）
    unsigned long long u1, s1, u2, s2;
    double used = 0, sys = 0;
    if (read_cgroup_cpu_stat(&u1, &s1)) {
      usleep(200000);
      if (read_cgroup_cpu_stat(&u2, &s2)) {
        double window = 200000.0 * cores; // 窗口微秒 × 配额核数
        if (window > 0) {
          used = clamp_pct((double)(u2 - u1) / window * 100);
          sys = clamp_pct((double)(s2 - s1) / window * 100);
        }
      }
    }
    double c = (double)((long)(cores * 10 + 0.5)) / 10; // 保留 1 位小数
    char b[16];
    cJSON_AddStringToObject(o, "brand", brand);
    cJSON_AddNumberToObject(o, "cpuNum", c);
    cJSON_AddNumberToObject(o, "physicalCores", c);
    snprintf(b, sizeof(b), "%.2f", used); cJSON_AddStringToObject(o, "used", b);
    snprintf(b, sizeof(b), "%.2f", sys); cJSON_AddStringToObject(o, "sys", b);
    snprintf(b, sizeof(b), "%.2f", clamp_pct(100 - used - sys)); cJSON_AddStringToObject(o, "free", b);
    cJSON_AddStringToObject(o, "scope", "container");
    return o;
  }

  // 整机视角：两次读 /proc/stat
  unsigned long long u1, s1, i1, t1, u2, s2, i2, t2;
  read_proc_stat(&u1, &s1, &i1, &t1);
  usleep(200000);
  read_proc_stat(&u2, &s2, &i2, &t2);
  double dt = (double)(t2 - t1);
  double used = 0, sys = 0, idle = 100;
  if (dt > 0) {
    used = (double)(u2 - u1) / dt * 100;
    sys = (double)(s2 - s1) / dt * 100;
    idle = (double)(i2 - i1) / dt * 100;
  }
  long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
  char b[16];
  cJSON_AddStringToObject(o, "brand", brand);
  cJSON_AddNumberToObject(o, "cpuNum", (double)ncpu);
  cJSON_AddNumberToObject(o, "physicalCores", (double)ncpu);
  snprintf(b, sizeof(b), "%.2f", used); cJSON_AddStringToObject(o, "used", b);
  snprintf(b, sizeof(b), "%.2f", sys); cJSON_AddStringToObject(o, "sys", b);
  snprintf(b, sizeof(b), "%.2f", idle); cJSON_AddStringToObject(o, "free", b);
  cJSON_AddStringToObject(o, "scope", "host");
  return o;
}

// ===== 内存 =====

// 读 cgroup v2 内存（used 扣 inactive_file）。非容器/无限制返回 false
static bool read_cgroup_mem(unsigned long long *used, unsigned long long *limit) {
  char buf[64];
  if (read_file("/sys/fs/cgroup/memory.max", buf, sizeof(buf)) < 0) return false;
  if (strncmp(buf, "max", 3) == 0) return false;
  *limit = strtoull(buf, NULL, 10);
  if (*limit == 0) return false;
  if (read_file("/sys/fs/cgroup/memory.current", buf, sizeof(buf)) < 0) return false;
  unsigned long long current = strtoull(buf, NULL, 10);
  unsigned long long inactive = 0;
  char stat[8192];
  if (read_file("/sys/fs/cgroup/memory.stat", stat, sizeof(stat)) >= 0) {
    match_kv_num(stat, "inactive_file", &inactive);
  }
  *used = current > inactive ? current - inactive : 0;
  return true;
}

static cJSON *build_mem(void) {
  cJSON *o = cJSON_CreateObject();
  char b[16];
  unsigned long long used_b, limit_b;
  if (read_cgroup_mem(&used_b, &limit_b)) {
    double total = (double)limit_b / (1024 * 1024 * 1024);
    double used = (double)used_b / (1024 * 1024 * 1024);
    snprintf(b, sizeof(b), "%.2f", total); cJSON_AddStringToObject(o, "total", b);
    snprintf(b, sizeof(b), "%.2f", used); cJSON_AddStringToObject(o, "used", b);
    snprintf(b, sizeof(b), "%.2f", total - used); cJSON_AddStringToObject(o, "free", b);
    snprintf(b, sizeof(b), "%.2f", total > 0 ? used / total * 100 : 0); cJSON_AddStringToObject(o, "usage", b);
    cJSON_AddStringToObject(o, "scope", "container");
    return o;
  }
  // /proc/meminfo（单位 kB）
  char buf[8192];
  unsigned long long total_kb = 0, free_kb = 0, avail_kb = 0;
  if (read_file("/proc/meminfo", buf, sizeof(buf)) >= 0) {
    match_kv_num(buf, "MemTotal:", &total_kb);
    match_kv_num(buf, "MemFree:", &free_kb);
    match_kv_num(buf, "MemAvailable:", &avail_kb);
  }
  double total = (double)(total_kb * 1024) / (1024 * 1024 * 1024);
  double used = (double)((total_kb - avail_kb) * 1024) / (1024 * 1024 * 1024);
  double free_g = (double)(free_kb * 1024) / (1024 * 1024 * 1024);
  snprintf(b, sizeof(b), "%.2f", total); cJSON_AddStringToObject(o, "total", b);
  snprintf(b, sizeof(b), "%.2f", used); cJSON_AddStringToObject(o, "used", b);
  snprintf(b, sizeof(b), "%.2f", free_g); cJSON_AddStringToObject(o, "free", b);
  snprintf(b, sizeof(b), "%.2f", total > 0 ? used / total * 100 : 0); cJSON_AddStringToObject(o, "usage", b);
  cJSON_AddStringToObject(o, "scope", "host");
  return o;
}

// ===== 系统信息 =====

// 本机 IP（跳过 loopback/link-local，取第一个 IPv4）。失败 127.0.0.1
static void get_local_ip(char *out, int size) {
  snprintf(out, size, "127.0.0.1");
  struct ifaddrs *ifaddr;
  if (getifaddrs(&ifaddr) != 0) return;
  char fallback[64] = "";
  for (struct ifaddrs *ifa = ifaddr; ifa; ifa = ifa->ifa_next) {
    if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
    struct sockaddr_in *sa = (struct sockaddr_in *)ifa->ifa_addr;
    unsigned long ip = ntohl(sa->sin_addr.s_addr);
    if ((ip >> 24) == 127) continue;                 // loopback
    if ((ip & 0xFFFF0000UL) == 0xA9FE0000UL) {        // 169.254.x.x link-local
      if (!fallback[0]) inet_ntop(AF_INET, &sa->sin_addr, fallback, sizeof(fallback));
      continue;
    }
    inet_ntop(AF_INET, &sa->sin_addr, out, size);
    freeifaddrs(ifaddr);
    return;
  }
  if (fallback[0]) snprintf(out, size, "%s", fallback);
  freeifaddrs(ifaddr);
}

static cJSON *build_sys(void) {
  cJSON *o = cJSON_CreateObject();
  struct utsname un;
  char host[256] = "unknown";
  if (gethostname(host, sizeof(host)) != 0) snprintf(host, sizeof(host), "unknown");
  char ip[64];
  get_local_ip(ip, sizeof(ip));
  cJSON_AddStringToObject(o, "computerName", host);
  if (uname(&un) == 0) {
    cJSON_AddStringToObject(o, "osName", un.sysname);
    cJSON_AddStringToObject(o, "osArch", un.machine);
  } else {
    cJSON_AddStringToObject(o, "osName", "linux");
    cJSON_AddStringToObject(o, "osArch", "");
  }
  cJSON_AddStringToObject(o, "computerIp", ip);
  return o;
}

// ===== 磁盘 =====

static const char *REAL_FS[] = {
  "ext4","ext3","ext2","xfs","btrfs","ntfs","vfat","fat32","apfs","hfs",
  "hfsplus","zfs","ufs","jfs","reiserfs","f2fs","exfat", NULL
};
static bool is_real_fs(const char *t) {
  for (int i = 0; REAL_FS[i]; i++) if (strcasecmp(t, REAL_FS[i]) == 0) return true;
  return false;
}

// /proc/mounts 八进制转义还原（\040 空格 等）
static void unescape_mount(const char *in, char *out, int size) {
  int j = 0;
  for (int i = 0; in[i] && j < size - 1; i++) {
    if (in[i] == '\\' && in[i+1] >= '0' && in[i+1] <= '7' &&
        in[i+2] >= '0' && in[i+2] <= '7' && in[i+3] >= '0' && in[i+3] <= '7') {
      out[j++] = (char)(((in[i+1]-'0')<<6) | ((in[i+2]-'0')<<3) | (in[i+3]-'0'));
      i += 3;
    } else {
      out[j++] = in[i];
    }
  }
  out[j] = '\0';
}

static int mount_depth(const char *p) {
  int d = 0;
  for (const char *s = p; *s; s++) if (*s == '/' && *(s+1) && *(s+1) != '/') d++;
  return d;
}
// a 比 b 更贴近根：段数更少，再字典序
static bool prefer_mount(const char *a, const char *b) {
  int da = mount_depth(a), db = mount_depth(b);
  if (da != db) return da < db;
  return strcmp(a, b) < 0;
}

static cJSON *make_disk(const char *dev, const char *fstype, const char *mount) {
  struct statvfs vfs;
  if (statvfs(mount, &vfs) != 0) return NULL;
  double total = (double)vfs.f_blocks * vfs.f_frsize / (1024.0*1024*1024);
  double free_g = (double)vfs.f_bfree * vfs.f_frsize / (1024.0*1024*1024);
  double used = total - free_g;
  double usage = total > 0 ? used / total * 100 : 0;
  cJSON *o = cJSON_CreateObject();
  char b[24];
  cJSON_AddStringToObject(o, "dirName", dev);
  cJSON_AddStringToObject(o, "sysTypeName", fstype);
  cJSON_AddStringToObject(o, "typeName", mount);
  snprintf(b, sizeof(b), "%.2f", total); cJSON_AddStringToObject(o, "total", b);
  snprintf(b, sizeof(b), "%.2f", free_g); cJSON_AddStringToObject(o, "free", b);
  snprintf(b, sizeof(b), "%.2f", used); cJSON_AddStringToObject(o, "used", b);
  snprintf(b, sizeof(b), "%.2f", usage); cJSON_AddStringToObject(o, "usage", b);
  return o;
}

#define MAX_DISKS 64
typedef struct { char dev[256]; char fstype[32]; char mount[512]; } dev_mount_t;

static cJSON *build_sys_files(void) {
  cJSON *arr = cJSON_CreateArray();
  dev_mount_t best[MAX_DISKS];
  int nbest = 0;

  FILE *f = fopen("/proc/mounts", "r");
  if (f) {
    char line[2048];
    while (fgets(line, sizeof(line), f)) {
      char dev_raw[512], mnt_raw[512], fstype[64];
      if (sscanf(line, "%511s %511s %63s", dev_raw, mnt_raw, fstype) != 3) continue;
      if (!is_real_fs(fstype)) continue;
      char dev[256], mount[512];
      unescape_mount(dev_raw, dev, sizeof(dev));
      unescape_mount(mnt_raw, mount, sizeof(mount));
      // 单文件 bind mount（挂载点非目录）排除
      struct statvfs vfs;
      if (statvfs(mount, &vfs) != 0) continue;
      // 按设备聚合，取最贴近根的挂载点
      int found = -1;
      for (int i = 0; i < nbest; i++) if (strcmp(best[i].dev, dev) == 0) { found = i; break; }
      if (found >= 0) {
        if (prefer_mount(mount, best[found].mount)) {
          snprintf(best[found].mount, sizeof(best[found].mount), "%s", mount);
          snprintf(best[found].fstype, sizeof(best[found].fstype), "%s", fstype);
        }
      } else if (nbest < MAX_DISKS) {
        snprintf(best[nbest].dev, sizeof(best[nbest].dev), "%s", dev);
        snprintf(best[nbest].fstype, sizeof(best[nbest].fstype), "%s", fstype);
        snprintf(best[nbest].mount, sizeof(best[nbest].mount), "%s", mount);
        nbest++;
      }
    }
    fclose(f);
  }

  // 按设备名排序（与 Go 端 sort.Strings 一致）
  for (int i = 0; i < nbest; i++)
    for (int j = i + 1; j < nbest; j++)
      if (strcmp(best[i].dev, best[j].dev) > 0) { dev_mount_t t = best[i]; best[i] = best[j]; best[j] = t; }

  for (int i = 0; i < nbest; i++) {
    cJSON *d = make_disk(best[i].dev, best[i].fstype, best[i].mount);
    if (d) cJSON_AddItemToArray(arr, d);
  }

  // 兜底根分区（len==0 与 Go 端一致）
  if (cJSON_GetArraySize(arr) == 0) {
    struct statvfs vfs;
    if (statvfs("/", &vfs) == 0) {
      cJSON *d = make_disk("/", "rootfs", "/");
      if (d) cJSON_AddItemToArray(arr, d);
    }
  }
  return arr;
}

// ===== node 运行时 =====

static cJSON *build_node(void) {
  cJSON *o = cJSON_CreateObject();
  long uptime = (long)(time(NULL) - g_proc_start);
  if (uptime < 0) uptime = 0;
  long days = uptime / 86400, hours = (uptime % 86400) / 3600, minutes = (uptime % 3600) / 60;
  char up[64];
  snprintf(up, sizeof(up), "%ld天%ld小时%ld分钟", days, hours, minutes);

  char cwd[1024] = "";
  if (!getcwd(cwd, sizeof(cwd))) cwd[0] = '\0';

  // execPath：当前可执行文件绝对路径（对齐 process.execPath）
  char exe[1024] = "";
  ssize_t exe_len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
  if (exe_len > 0) exe[exe_len] = '\0'; else exe[0] = '\0';

  // argv：完整命令行（对齐 process.argv.join(' ')）。/proc/self/cmdline 以 NUL 分隔参数
  char argv[2048] = "";
  FILE *cf = fopen("/proc/self/cmdline", "rb");
  if (cf) {
    size_t n = fread(argv, 1, sizeof(argv) - 1, cf);
    fclose(cf);
    for (size_t i = 0; i + 1 < n; i++) if (argv[i] == '\0') argv[i] = ' '; // NUL → 空格
    argv[n > 0 ? n : 0] = '\0';
  }

  // loadavg
  cJSON *load = cJSON_CreateArray();
  char buf[256];
  if (read_file("/proc/loadavg", buf, sizeof(buf)) >= 0) {
    double l1 = 0, l5 = 0, l15 = 0;
    sscanf(buf, "%lf %lf %lf", &l1, &l5, &l15);
    cJSON_AddItemToArray(load, cJSON_CreateNumber(l1));
    cJSON_AddItemToArray(load, cJSON_CreateNumber(l5));
    cJSON_AddItemToArray(load, cJSON_CreateNumber(l15));
  } else {
    for (int i = 0; i < 3; i++) cJSON_AddItemToArray(load, cJSON_CreateNumber(0));
  }

  struct utsname un;
  cJSON_AddStringToObject(o, "title", "qadmin_c");
  cJSON_AddStringToObject(o, "version", (uname(&un) == 0) ? un.release : "");
  cJSON_AddStringToObject(o, "uptime", up);
  cJSON_AddStringToObject(o, "execPath", exe);
  cJSON_AddStringToObject(o, "cwd", cwd);
  cJSON_AddStringToObject(o, "argv", argv);
  cJSON_AddItemToObject(o, "loadAvg", load);
  return o;
}

// ===== 对外构建（供 dashboard 复用）=====

cJSON *mon_server_build_info(void) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddItemToObject(o, "cpu", build_cpu());
  cJSON_AddItemToObject(o, "mem", build_mem());
  cJSON_AddItemToObject(o, "sys", build_sys());
  cJSON_AddItemToObject(o, "sysFiles", build_sys_files());
  cJSON_AddItemToObject(o, "node", build_node());
  return o;
}

// GET /monitor/server
static enum MHD_Result do_server(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:server:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *info = mon_server_build_info();
  char *djson = cJSON_PrintUnformatted(info);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(info);
  return ret;
}

// ========== 路由分发（主控在 router.c 调用）==========
enum MHD_Result register_server_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  if (strcmp(p, "/monitor/server") != 0) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  if (strcmp(m, "GET") == 0) return do_server(conn, ctx);
  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

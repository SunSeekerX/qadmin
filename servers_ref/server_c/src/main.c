// 入口：env_load → db/redis 初始化 → worker 心跳 → 起 MHD daemon
// MHD 请求生命周期：POST body 分块累积到 con_cls，请求完成后剥前缀建 ctx 分发
#include "common/env.h"
#include "common/db.h"
#include "common/redis.h"
#include "router.h"
#include "modules/monitor/frontend_native.h"
#include "modules/monitor/worker_stream.h"
#include "worker/worker.h"
#include "modules/monitor/cron.h"
#include "handlers.h"
#include "common/i18n_catalog.h"
#include "common/http.h"
#include "common/log.h"

#include <microhttpd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <netdb.h>
#include <arpa/inet.h>

// 每请求累积状态
typedef struct {
  char *body;
  size_t body_len;
  size_t body_cap;
  int frontend_oversized;
} req_state_t;

// 剥离 api_global_prefix，返回剩余 path 指针（指向 url 内部）
static const char *strip_prefix(const char *url) {
  const char *prefix = g_env.api_global_prefix;
  if (prefix && prefix[0]) {
    size_t plen = strlen(prefix);
    if (strncmp(url, prefix, plen) == 0) return url + plen;
  }
  return url;
}

// 取请求头（MHD），缺失返回 NULL
static const char *get_header(struct MHD_Connection *conn, const char *name) {
  return MHD_lookup_connection_value(conn, MHD_HEADER_KIND, name);
}

// 取客户端 IP（骨架：用 socket 地址简单解析，失败回退 127.0.0.1）
static void get_client_ip(struct MHD_Connection *conn, char *out, int size) {
  const union MHD_ConnectionInfo *ci =
      MHD_get_connection_info(conn, MHD_CONNECTION_INFO_CLIENT_ADDRESS);
  // 优先用反代头（对齐 NestJS getReqIP 信任 X-Forwarded-For）
  const char *xff = get_header(conn, "X-Forwarded-For");
  if (xff && xff[0]) {
    // 取第一个 IP
    int i = 0;
    for (; xff[i] && xff[i] != ',' && i < size - 1; i++) out[i] = xff[i];
    out[i] = '\0';
    return;
  }
  (void)ci;
  strncpy(out, "127.0.0.1", size - 1);
  out[size - 1] = '\0';
}

static enum MHD_Result on_request(void *cls, struct MHD_Connection *conn,
                                  const char *url, const char *method,
                                  const char *version, const char *upload_data,
                                  size_t *upload_data_size, void **con_cls) {
  (void)cls;
  (void)version;

  // 首次调用：分配请求状态
  if (*con_cls == NULL) {
    req_state_t *st = calloc(1, sizeof(req_state_t));
    *con_cls = st;
    const char *length=get_header(conn,"Content-Length");
    const size_t telemetry_limit=!strcmp(strip_prefix(url),"/monitor/frontend/config")?262144:65536;
    if(strncmp(strip_prefix(url),"/monitor/frontend/",18)==0 && length && strtoull(length,NULL,10)>telemetry_limit)
      return http_send_error_status(conn,413,413,"telemetry exceeds 64 KiB");
    return MHD_YES;
  }

  req_state_t *st = (req_state_t *)*con_cls;

  // POST body 分块累积
  if (*upload_data_size != 0) {
    const size_t telemetry_limit=!strcmp(strip_prefix(url),"/monitor/frontend/config")?262144:65536;
    if(strncmp(strip_prefix(url),"/monitor/frontend/",18)==0 && (st->frontend_oversized || st->body_len+*upload_data_size>telemetry_limit)){
      st->frontend_oversized=1;*upload_data_size=0;
      MHD_set_connection_option(conn,MHD_CONNECTION_OPTION_TIMEOUT,(unsigned int)5);
      return MHD_YES;
    }
    size_t need = st->body_len + *upload_data_size + 1;
    if (need > st->body_cap) {
      st->body_cap = need;
      st->body = realloc(st->body, st->body_cap);
    }
    memcpy(st->body + st->body_len, upload_data, *upload_data_size);
    st->body_len += *upload_data_size;
    st->body[st->body_len] = '\0';
    *upload_data_size = 0;
    return MHD_YES;
  }

  // body 接收完毕，构建 ctx 并分发
  if(st->frontend_oversized)return http_send_error_status(conn,413,413,"telemetry exceeds 64 KiB");
  const char *accept_lang_hdr = get_header(conn, "Accept-Language");
  const char *lang = i18n_negotiate(accept_lang_hdr);
  char client_ip[64];
  get_client_ip(conn, client_ip, sizeof(client_ip));

  // CORS 预检
  if (strcmp(method, "OPTIONS") == 0 && strncmp(strip_prefix(url),"/monitor/frontend/",18)!=0) {
    struct MHD_Response *resp = MHD_create_response_from_buffer(0, (void *)"", MHD_RESPMEM_PERSISTENT);
    MHD_add_response_header(resp, "Access-Control-Allow-Origin", "*");
    MHD_add_response_header(resp, "Access-Control-Allow-Methods", "GET,POST,OPTIONS");
    MHD_add_response_header(resp, "Access-Control-Allow-Headers", "Authorization,Content-Type,tenant-id,Accept-Language");
    enum MHD_Result r = MHD_queue_response(conn, 204, resp);
    MHD_destroy_response(resp);
    return r;
  }

  http_ctx_t ctx = { 0 };
  ctx.method = method;
  ctx.path = strip_prefix(url);
  ctx.authorization = get_header(conn, "Authorization");
  ctx.accept_language = lang;
  ctx.tenant_id_hdr = get_header(conn, "tenant-id");
  ctx.user_agent = get_header(conn, "User-Agent");
  ctx.client_ip = client_ip;
  ctx.body = st->body;
  ctx.body_len = st->body_len;

  // API 访问日志采集：分发前复位线程局部响应观测 + 记开始时刻；分发后读观测落库（热路径 fire-and-forget）
  http_obs_reset();
  struct timespec start_ts;
  clock_gettime(CLOCK_MONOTONIC, &start_ts);
  double start_ms = start_ts.tv_sec * 1000.0 + start_ts.tv_nsec / 1e6;

  enum MHD_Result ret = router_dispatch(conn, &ctx);
  api_log_capture(conn, &ctx, start_ms);
  return ret;
}

static void on_request_completed(void *cls, struct MHD_Connection *conn,
                                 void **con_cls, enum MHD_RequestTerminationCode toe) {
  (void)cls;
  (void)conn;
  (void)toe;
  req_state_t *st = (req_state_t *)*con_cls;
  if (st) {
    free(st->body);
    free(st);
    *con_cls = NULL;
  }
}

static volatile sig_atomic_t g_running = 1;
static void on_signal(int sig) { (void)sig; g_running = 0; }

int main(void) {
  env_load();
  db_init();
  redis_init();
  worker_start();
  cron_start();
  resource_cron_start();
  diag_bus_start();
  frontend_monitor_start();
  api_log_cron_start();
  proxy_health_cron_start();
  proxy_stress_start();

  struct MHD_Daemon *daemon = MHD_start_daemon(
      MHD_USE_INTERNAL_POLLING_THREAD | MHD_USE_THREAD_PER_CONNECTION,
      g_env.server_port, NULL, NULL,
      &on_request, NULL,
      MHD_OPTION_NOTIFY_COMPLETED, &on_request_completed, NULL,
      MHD_OPTION_END);
  if (daemon == NULL) {
    log_error("main", "MHD 启动失败，端口 %d", g_env.server_port);
    return 1;
  }
  // 启动 Banner（对齐 llysc/Go/Rust 多行彩色格式）
  char banner_ip[64] = "127.0.0.1";
  {
    char host[256] = {0};
    if (gethostname(host, sizeof(host) - 1) == 0) {
      struct hostent *he = gethostbyname(host);
      if (he && he->h_addr_list[0])
        strncpy(banner_ip, inet_ntoa(*(struct in_addr *)he->h_addr_list[0]), sizeof(banner_ip) - 1);
    }
  }
  char biz_buf[32] = {0};
  {
    time_t now = time(NULL);
    setenv("TZ", g_env.biz_timezone, 1);
    tzset();
    struct tm local;
    localtime_r(&now, &local);
    strftime(biz_buf, sizeof(biz_buf), "%Y-%m-%d %H:%M:%S", &local);
    setenv("TZ", "UTC", 1);
    tzset();
  }
  char locale_buf[64] = {0};
  {
    time_t now2 = time(NULL);
    struct tm loc2;
    localtime_r(&now2, &loc2);
    strftime(locale_buf, sizeof(locale_buf), "%Y-%m-%d %H:%M:%S %z", &loc2);
  }
  printf("\n");
  printf("     \033[36m[PID %d] App running at:\033[0m\n", getpid());
  printf("     - APP_ENV:  \033[32m%s\033[0m\n", g_env.app_env);
  printf("     - Locale:   \033[32m%s\033[0m\n", locale_buf);
  printf("     - 业务时区: \033[33m%s\033[0m\n", biz_buf);
  printf("     - Local:    \033[32mhttp://localhost:%d%s/\033[0m\n", g_env.server_port, g_env.api_global_prefix);
  printf("     - Network:  \033[32mhttp://%s:%d%s/\033[0m\n", banner_ip, g_env.server_port, g_env.api_global_prefix);
  printf("\n");

  signal(SIGINT, on_signal);
  signal(SIGTERM, on_signal);
  while (g_running) sleep(1);
  fo_stop();

  worker_stream_stop();
  MHD_stop_daemon(daemon);
  log_info("main", "已停止");
  return 0;
}

// 代理池 ClickHouse 统计端点（biz proxy_pool，base=/proxy，与 proxy CRUD 共用前缀）
// 对齐 NestJS proxy_stats_ch.service.ts/proxy_pool.controller.ts（stats 段 + per-proxy CH 子路径）
//
// 认领的端点（内部跑 auth_guard；读统计仅需登录，对齐 controller 未加 @RequiresPermissions）：
//   GET /proxy/stats/dashboard        统计仪表盘（errorStats/latencyTrend/trafficDist/summary）
//   GET /proxy/stats/switch-logs      代理切换日志（{rows,total}）
//   GET /proxy/:id/latency-trend      单代理延迟趋势
//   GET /proxy/:id/context-history    单代理 per-context CH 历史统计
//   注：/proxy/:id/context-stats 为「运行态 per-context」（Redis 路由态，非 CH），server_c 无运行态引擎，
//       仍归 503 降级；由 proxy CRUD 注册器认领或本注册器认领均可，这里一并认领保持 stats 入口单一。
//
// CH 为弱依赖（仅分析用，缺失不阻塞业务）。server_c 无对外 HTTP 客户端库（无 libcurl，无裸 socket 出站封装），
//   且 env 无 CH 连接配置，无法连 CH HTTP 接口（8123）。据契约「弱依赖：不可用 → 503 降级，不阻塞、
//   不伪装成空/0」，本模块所有端点过守卫后统一返回 HTTP 503 { code:503, msg }（对齐 NestJS
//   ClickHouseUnavailableException 形态，与 modules/monitor/clickhouse.c 一致）。
// 真实 CH 查询见 knownGaps（需引入 HTTP 客户端库 + CH 连接配置）。
#include "handlers.h"
#include "common/authz.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// CH 不可用降级响应：真实 HTTP 503 + { code:503, msg }（逐字对齐 NestJS ClickHouseUnavailableException）
static enum MHD_Result ch_unavailable(struct MHD_Connection *conn) {
  return http_send_error_status(conn, 503, 503, "统计数据暂不可用，请稍后重试");
}

// 判断 /proxy/:id/<sub> 是否为本模块认领的 CH 子路径（latency-trend/context-history/context-stats）
static bool is_proxy_ch_sub(const char *rest) {
  if (rest[0] != '/') return false;
  const char *seg = rest + 1;
  const char *slash = strchr(seg, '/');
  if (!slash) return false;
  // seg 必须是纯数字 id
  for (const char *c = seg; c < slash; c++) if (*c < '0' || *c > '9') return false;
  const char *sub = slash + 1;
  return strcmp(sub, "latency-trend") == 0 || strcmp(sub, "context-history") == 0 ||
         strcmp(sub, "context-stats") == 0;
}

// ========== 路由分发 ==========

enum MHD_Result register_proxy_stats_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  if (strcmp(m, "GET") != 0) return MHD_NO;

  const char *rest = NULL;
  if (strncmp(p, "/proxy/", 7) == 0) rest = p + 6;  // 含前导 '/'
  if (!rest) return MHD_NO;

  bool is_stats = strncmp(rest, "/stats/", 7) == 0;
  bool is_ch_sub = is_proxy_ch_sub(rest);
  if (!is_stats && !is_ch_sub) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 先跑 JWT 守卫（读统计仅需登录，对齐 controller 这些端点无 @RequiresPermissions）
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  // 已知统计端点 → CH 不可用降级 503
  if (is_stats) {
    if (strcmp(rest, "/stats/dashboard") == 0 || strcmp(rest, "/stats/switch-logs") == 0)
      return ch_unavailable(conn);
    return http_send_biz_error(conn, lang, "NOT_FOUND");
  }
  // /proxy/:id/(latency-trend|context-history|context-stats)
  return ch_unavailable(conn);
}

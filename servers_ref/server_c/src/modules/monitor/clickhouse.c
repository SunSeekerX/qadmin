// ClickHouse 管理（监控）端点。对齐 NestJS mon_clickhouse.controller.ts（/monitor/clickhouse/*）
// CH 为弱依赖（仅分析用，缺失不阻塞业务）。server_c 当前无对外 HTTP 客户端库（无 libcurl-dev、
//   无裸 socket 出站封装），且 env 无 CH 连接配置，故无法连 CH HTTP 接口（8123）。
// 据契约「弱依赖：不可用 → 503 降级，不阻塞、不伪装成空/0」，本模块所有端点统一返回 HTTP 503
//   { code:503, msg:"统计数据暂不可用，请稍后重试" }（对齐 NestJS ClickHouseUnavailableException 形态）。
// 鉴权仍按 NestJS 守卫顺序先行：auth_guard(JWT) + 权限串（读 monitor:clickhouse:list / DDL monitor:clickhouse:ddl），
//   通过守卫后再回 503——即无权限得 403、有权限得 503，与「CH 在线时的真实行为」一致。
// 真实 HTTP 查询/schema-diff/execute-ddl 见 knownGaps（需引入 HTTP 客户端库 + CH 连接配置）。
// 路由经 register_clickhouse_routes 统一接入 router.c
#include "handlers.h"
#include "common/authz.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// 发送 CH 不可用降级响应：真实 HTTP 503 + { code:503, msg }（对齐 NestJS filter 对 ClickHouseUnavailableException 的映射）
static enum MHD_Result ch_unavailable(struct MHD_Connection *conn) {
  // msg 逐字对齐 NestJS ClickHouseUnavailableException 默认消息
  return http_send_error_status(conn, 503, 503, "统计数据暂不可用，请稍后重试");
}

// ========== 路由分发（主控在 router.c 调用）==========
enum MHD_Result register_clickhouse_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/monitor/clickhouse";
  size_t blen = strlen(base);
  int is_ch = strcmp(p, base) == 0 || strncmp(p, "/monitor/clickhouse/", 20) == 0;
  if (!is_ch) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;  // "" | "/tables" | "/execute-ddl" | ...

  // execute-ddl 需 monitor:clickhouse:ddl，其余读端点需 monitor:clickhouse:list
  const char *perm = (strcmp(m, "POST") == 0 && strcmp(rest, "/execute-ddl") == 0)
                       ? "monitor:clickhouse:ddl" : "monitor:clickhouse:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  // 已知端点（路径属本模块）→ CH 不可用降级 503；其余 → NOT_FOUND
  if (strcmp(m, "GET") == 0 && (strcmp(rest, "/tables") == 0 ||
      strncmp(rest, "/columns/", 9) == 0 || strncmp(rest, "/data/", 6) == 0 ||
      strncmp(rest, "/create-sql/", 12) == 0 || strcmp(rest, "/ddl-content") == 0 ||
      strcmp(rest, "/schema-snapshot") == 0 || strcmp(rest, "/schema-diff") == 0))
    return ch_unavailable(conn);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/execute-ddl") == 0)
    return ch_unavailable(conn);

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

// monitor 定时任务管理端点（CRUD + 执行一次 + 改状态 + 调度日志）
// 逐字对齐 NestJS mon_job.controller.ts（/monitor/job/* 与 /monitor/jobLog/*）
// 所有端点鉴权：本文件内先跑 auth_guard 注入 ctx->auth_user_id，再 authz_require 判权限串
// 路由经 register_job_routes 统一接入 router.c（签名对齐 register_notice_routes）
// export 未实现（server_c 无 excel 能力，见 knownGaps）
#include "handlers.h"
#include "common/authz.h"
#include "modules/monitor/cron.h"
#include "modules/monitor/db_job.h"
#include "modules/monitor/db_monlog.h"
#include "common/env.h"
#include "common/http.h"
#include "common/time_util.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// 取查询参数（缺失返回 NULL）
static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// 取 body 字符串字段（缺失返回 def）
static const char *json_str(cJSON *body, const char *key, const char *def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : def;
}

// 取 body 数字字段（缺失返回 def；字符串数字也接受）
static long json_num(cJSON *body, const char *key, long def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  if (cJSON_IsNumber(it)) return (long)it->valuedouble;
  if (cJSON_IsString(it) && it->valuestring[0]) return atol(it->valuestring);
  return def;
}

// 解析逗号分隔 id 串到 out（最多 max），返回数量
static int parse_id_list(const char *s, long *out, int max) {
  int n = 0;
  if (!s) return 0;
  const char *p = s;
  while (*p && n < max) {
    char *end;
    long v = strtol(p, &end, 10);
    if (end == p) break;
    out[n++] = v;
    p = end;
    while (*p == ',') p++;
  }
  return n;
}

// 校验 invoke_target 是否为已注册的 cron handler（对齐 NestJS analysisinvokeTarget）。
// cron.c 的注册表为私有且不可改，此处镜像其注册的命名 handler 集合（启动期 cron_start 只注册 "demo"，
// 其余 resource/api_log/proxy_health 为独立 pthread cron，非具名 invoke_target）。新增 handler 时两处同步
static bool invoke_target_registered(const char *target) {
  if (!target || !target[0]) return false;
  static const char *names[] = { "demo" };
  for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
    if (strcmp(names[i], target) == 0) return true;
  }
  return false;
}

// ========== sys_job 端点 ==========

// POST /monitor/job (add) / PUT /monitor/job (update)
static enum MHD_Result do_add_or_update(struct MHD_Connection *conn, http_ctx_t *ctx, bool is_update) {
  const char *lang = ctx->accept_language;
  const char *perm = is_update ? "monitor:job:edit" : "monitor:job:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long job_id = is_update ? json_num(body, "jobId", 0) : 0;
  if (is_update && job_id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }

  // invoke_target 必须为已注册 handler（对齐 NestJS analysisinvokeTarget，新增/编辑均校验）
  const char *invoke_target = json_str(body, "invokeTarget", "");
  if (!invoke_target_registered(invoke_target)) {
    char msg[256];
    snprintf(msg, sizeof(msg), "调用目标未注册: %s", invoke_target);
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, msg);
  }

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r;
  if (is_update) {
    r = db_job_update(job_id, json_str(body, "jobName", ""), json_str(body, "jobGroup", "DEFAULT"),
                      invoke_target, json_str(body, "cronExpression", ""),
                      json_str(body, "misfirePolicy", "3"), json_str(body, "concurrent", "1"),
                      json_str(body, "status", "0"), json_str(body, "tenantScope", "0"),
                      json_str(body, "remark", ""), user_name);
  } else {
    r = db_job_add(json_str(body, "jobName", ""), json_str(body, "jobGroup", "DEFAULT"),
                   invoke_target, json_str(body, "cronExpression", ""),
                   json_str(body, "misfirePolicy", "3"), json_str(body, "concurrent", "1"),
                   json_str(body, "status", "0"), json_str(body, "tenantScope", "0"),
                   json_str(body, "remark", ""), user_name);
  }
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // @Log 操作审计（新增 businessType="2" / 修改 "3"）
  db_oper_log_insert("定时任务", is_update ? "3" : "2",
    is_update ? "JobController.update()" : "JobController.add()",
    ctx->method, user_name, "", ctx->path, ctx->client_ip, ctx->body, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// GET /monitor/job/list
static enum MHD_Result do_job_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:job:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_job_list_json(q(conn, "jobName"), q(conn, "jobGroup"), q(conn, "status"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /monitor/job/:jobId
static enum MHD_Result do_job_one(struct MHD_Connection *conn, http_ctx_t *ctx, long job_id) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:job:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char *data = db_job_one_json(job_id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// PUT /monitor/job/run（手动执行一次）
static enum MHD_Result do_run(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:job:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long job_id = json_num(body, "jobId", 0);
  cJSON_Delete(body);
  if (job_id <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  int rc = cron_run_once(job_id);
  if (rc == -1) return http_send_error(conn, lang, 500, "该任务的 handler 未注册，无法执行");
  if (rc == -2) return http_send_error(conn, lang, 500, "任务仍在运行，已按禁止并发策略跳过");
  if (rc != 0) return http_send_error(conn, lang, 500, "执行失败");
  // @Log 操作审计（手动执行一次 businessType="1" 其它）
  char run_user[64];
  authz_current_user_name(ctx, run_user, sizeof(run_user));
  db_oper_log_insert("定时任务", "1", "JobController.run()",
    ctx->method, run_user, "", ctx->path, ctx->client_ip, ctx->body, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// PUT /monitor/job/changeStatus
static enum MHD_Result do_change_status(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:job:changeStatus";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long job_id = json_num(body, "jobId", 0);
  const char *status = json_str(body, "status", "0");
  if (job_id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_job_change_status(job_id, status, user_name);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // @Log 操作审计（改状态 businessType="3" 更新）
  db_oper_log_insert("定时任务", "3", "JobController.changeStatus()",
    ctx->method, user_name, "", ctx->path, ctx->client_ip, ctx->body, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// DELETE /monitor/job/:jobIds
static enum MHD_Result do_job_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:job:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  long job_ids[256];
  int count = parse_id_list(ids_str, job_ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_job_delete(job_ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // @Log 操作审计（删除 businessType="4"）
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_oper_log_insert("定时任务", "4", "JobController.delete()",
    ctx->method, user_name, "", ctx->path, ctx->client_ip, ids_str, 0, "");
  return http_send_ok(conn, lang, NULL);
}

// ========== mon_job_log 端点 ==========

// GET /monitor/jobLog/list
static enum MHD_Result do_log_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:job:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  // 业务时区日期范围（前端传 params[beginTime]/params[endTime]，业务时区墙钟串）→ UTC（DB 存 UTC），对齐 NestJS bizDateRangeWhere
  const char *begin_in = q(conn, "params[beginTime]");
  const char *end_in = q(conn, "params[endTime]");
  char lo[20], hi[20];
  const char *begin_use = (begin_in && biz_begin_to_utc(begin_in, g_env.biz_timezone, lo, sizeof(lo))) ? lo : NULL;
  const char *end_use = (end_in && biz_end_inclusive_to_utc(end_in, g_env.biz_timezone, hi, sizeof(hi))) ? hi : NULL;
  char *data = db_job_log_list_json(q(conn, "jobName"), q(conn, "jobGroup"), q(conn, "status"),
                                    begin_use, end_use, page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// DELETE /monitor/jobLog/clean
static enum MHD_Result do_log_clean(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:job:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  db_result_t r = db_job_log_clean();
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// DELETE /monitor/jobLog/:jobLogIds
static enum MHD_Result do_log_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:job:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  long log_ids[1024];
  int count = parse_id_list(ids_str, log_ids, 1024);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_job_log_delete(log_ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// ========== 路由分发（主控在 router.c 调用）==========
// /monitor/jobLog 优先于 /monitor/job 判定（jobLog 不是 job 的子路径，前缀不冲突，但显式先判更清晰）
enum MHD_Result register_job_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *log_base = "/monitor/jobLog";
  size_t log_blen = strlen(log_base);
  int is_log = strcmp(p, log_base) == 0 || strncmp(p, "/monitor/jobLog/", 16) == 0;

  const char *job_base = "/monitor/job";
  size_t job_blen = strlen(job_base);
  int is_job = strcmp(p, job_base) == 0 || strncmp(p, "/monitor/job/", 13) == 0;

  if (!is_log && !is_job) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 所有端点均需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  // ===== jobLog =====
  if (is_log) {
    const char *rest = p + log_blen;  // "" | "/list" | "/clean" | "/export" | "/1,2,3"
    if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return do_log_list(conn, ctx);
    if (strcmp(m, "DELETE") == 0 && strcmp(rest, "/clean") == 0) return do_log_clean(conn, ctx);
    if (strcmp(m, "DELETE") == 0 && rest[0] == '/' && rest[1] != '\0' && !strchr(rest + 1, '/')) {
      return do_log_delete(conn, ctx, rest + 1);
    }
    return http_send_biz_error(conn, lang, "NOT_FOUND");  // 含未实现的 POST /export
  }

  // ===== job =====
  const char *rest = p + job_blen;  // "" | "/list" | "/run" | "/changeStatus" | "/export" | "/123"
  if (strcmp(m, "POST") == 0 && rest[0] == '\0') return do_add_or_update(conn, ctx, false);
  if (strcmp(m, "PUT") == 0 && rest[0] == '\0') return do_add_or_update(conn, ctx, true);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return do_job_list(conn, ctx);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/run") == 0) return do_run(conn, ctx);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/changeStatus") == 0) return do_change_status(conn, ctx);

  // 参数化路径 /monitor/job/{id}（rest 形如 "/123" 或 "/1,2,3"）
  if (rest[0] == '/' && rest[1] != '\0' && !strchr(rest + 1, '/')) {
    const char *id_str = rest + 1;
    if (strcmp(m, "GET") == 0) return do_job_one(conn, ctx, atol(id_str));
    if (strcmp(m, "DELETE") == 0) return do_job_delete(conn, ctx, id_str);
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");  // 含未实现的 POST /export
}

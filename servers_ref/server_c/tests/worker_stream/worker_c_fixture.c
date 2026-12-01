#include "modules/monitor/worker_stream.h"
#include "modules/monitor/mon_worker.h"
#include "common/authz.h"
#include "common/env.h"
#include "handlers.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile LONG metric_value = 101, samples, allowed = 1, tenant_valid = 1, running = 1;
env_t g_env;
const char *db_tenant_valid(long id) { return id == 0 || InterlockedCompareExchange(&tenant_valid, 0, 0) ? NULL : "TENANT_EXPIRED"; }
const char *auth_guard(http_ctx_t *context) {
  if (!context->authorization || strcmp(context->authorization, "Bearer worker") || !InterlockedCompareExchange(&allowed, 0, 0)) return "SESSION_EXPIRED";
  context->auth_user_id = 7;
  context->auth_tenant_id = 77;
  return NULL;
}
const char *authz_require(http_ctx_t *context, const char *const *permissions, int count, authz_logical_t mode) {
  (void)context; (void)mode;
  return count == 1 && !strcmp(permissions[0], "monitor:resource:list") ? NULL : "FORBIDDEN";
}
cJSON *mon_worker_build_metrics(void) {
  InterlockedIncrement(&samples);
  cJSON *data = cJSON_CreateObject(), *workers = cJSON_CreateArray(), *metrics = cJSON_CreateObject();
  cJSON *worker = cJSON_CreateObject();
  cJSON_AddStringToObject(worker, "id", "go_fixture");
  cJSON_AddItemToArray(workers, worker);
  cJSON_AddNumberToObject(metrics, "value", InterlockedCompareExchange(&metric_value, 0, 0));
  cJSON_AddItemToObject(data, "workers", workers);
  cJSON_AddItemToObject(data, "metrics", metrics);
  cJSON_AddItemToObject(data, "slots", cJSON_CreateObject());
  return data;
}
static enum MHD_Result json_response(struct MHD_Connection *connection, unsigned int status, const char *body) {
  struct MHD_Response *response = MHD_create_response_from_buffer(strlen(body), (void *)body, MHD_RESPMEM_MUST_COPY);
  MHD_add_response_header(response, "Content-Type", "application/json");
  enum MHD_Result result = MHD_queue_response(connection, status, response);
  MHD_destroy_response(response);
  return result;
}
enum MHD_Result http_send_biz_error(struct MHD_Connection *connection, const char *lang, const char *code) {
  (void)lang; (void)code;
  return json_response(connection, 403, "{}");
}
static enum MHD_Result request(void *unused, struct MHD_Connection *connection, const char *url, const char *method, const char *version, const char *upload, size_t *size, void **state) {
  (void)unused; (void)method; (void)version; (void)upload;
  if (!*state) { *state = (void *)1; return MHD_YES; }
  if (*size) { *size = 0; return MHD_YES; }
  if (!strcmp(url, "/fixture/state")) {
    char body[128];
    snprintf(body, sizeof(body), "{\"samples\":%ld}", InterlockedCompareExchange(&samples, 0, 0));
    return json_response(connection, 200, body);
  }
  if (!strcmp(url, "/fixture/value")) {
    const char *value = MHD_lookup_connection_value(connection, MHD_GET_ARGUMENT_KIND, "value");
    InterlockedExchange(&metric_value, value ? atoi(value) : 0);
    return json_response(connection, 200, "{}");
  }
  if (!strcmp(url, "/fixture/revoke")) { InterlockedExchange(&allowed, 0); return json_response(connection, 200, "{}"); }
  if (!strcmp(url, "/fixture/tenant-expire")) { InterlockedExchange(&tenant_valid, 0); return json_response(connection, 200, "{}"); }
  if (!strcmp(url, "/fixture/restore")) { InterlockedExchange(&allowed, 1); InterlockedExchange(&tenant_valid, 1); return json_response(connection, 200, "{}"); }
  if (!strcmp(url, "/fixture/stop")) { InterlockedExchange(&running, 0); return json_response(connection, 200, "{}"); }
  if (!strcmp(url, "/api-c/monitor/dashboard/worker-stream")) {
    http_ctx_t context = {0};
    context.authorization = MHD_lookup_connection_value(connection, MHD_HEADER_KIND, "Authorization");
    context.accept_language = "en";
    const char *permission = "monitor:resource:list";
    if (auth_guard(&context) || authz_require(&context, &permission, 1, AUTHZ_OR)) return json_response(connection, 403, "{}");
    return worker_stream_response(connection, &context);
  }
  return json_response(connection, 404, "{}");
}
int main(int argc, char **argv) {
  g_env.tenant_enable = true;
  unsigned short port = (unsigned short)atoi(argv[1]);
  (void)argc;
  struct MHD_Daemon *daemon = MHD_start_daemon(MHD_USE_INTERNAL_POLLING_THREAD | MHD_USE_THREAD_PER_CONNECTION, port, NULL, NULL, request, NULL, MHD_OPTION_END);
  if (!daemon) return 1;
  puts("worker fixture ready"); fflush(stdout);
  while (InterlockedCompareExchange(&running, 0, 0)) Sleep(50);
  worker_stream_stop();
  MHD_stop_daemon(daemon);
  return 0;
}

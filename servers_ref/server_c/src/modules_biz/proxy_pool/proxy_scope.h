#ifndef QADMIN_PROXY_SCOPE_H
#define QADMIN_PROXY_SCOPE_H
#include "common/http.h"
#include "common/env.h"
// Disabled isolation retains the shared CRUD view; newly created resources/config/task identity use owner 0.
static inline long proxy_tenant(const http_ctx_t *ctx) {
  return g_env.tenant_enable ? ctx->auth_tenant_id : -1;
}
static inline long proxy_owner(const http_ctx_t *ctx) {
  return g_env.tenant_enable ? ctx->auth_tenant_id : 0;
}
#endif

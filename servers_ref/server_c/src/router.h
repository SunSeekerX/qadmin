// HTTP 路由分发（strcmp method + path 匹配）
#ifndef QADMIN_ROUTER_H
#define QADMIN_ROUTER_H

#include <microhttpd.h>
#include "common/http.h"

// 分发请求到对应 handler。path 已剥离 api_global_prefix
enum MHD_Result router_dispatch(struct MHD_Connection *conn, http_ctx_t *ctx);

#endif

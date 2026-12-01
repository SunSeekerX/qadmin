#ifndef QADMIN_WORKER_STREAM_H
#define QADMIN_WORKER_STREAM_H

#include "common/http.h"

enum MHD_Result worker_stream_response(struct MHD_Connection *connection, http_ctx_t *context);
void worker_stream_stop(void);

#endif

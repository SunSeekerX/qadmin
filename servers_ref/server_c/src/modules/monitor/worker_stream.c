#include "modules/monitor/worker_stream.h"
#include "modules/monitor/mon_worker.h"
#include "handlers.h"
#include "common/authz.h"
#include "common/env.h"
#include "modules/system/db_tenant.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <winsock2.h>
#else
#include <errno.h>
#include <sys/socket.h>
#endif

static pthread_mutex_t feed_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t feed_changed = PTHREAD_COND_INITIALIZER;
static pthread_t feed_thread;
static bool feed_started, feed_stopped;
static size_t feed_subscribers;
static uint64_t feed_tick, feed_revision;
static char *feed_snapshot;

typedef struct {
  struct MHD_Connection *connection;
  http_ctx_t context;
  uint64_t tick, revision;
  time_t last_sent;
  bool initialized;
  char *frame;
  size_t frame_size, frame_offset;
} worker_stream_t;

static void *sample_workers(void *unused) {
  (void)unused;
  pthread_mutex_lock(&feed_mutex);
  while (!feed_stopped) {
    while (!feed_stopped && !feed_subscribers) pthread_cond_wait(&feed_changed, &feed_mutex);
    if (feed_stopped) break;
    pthread_mutex_unlock(&feed_mutex);
    cJSON *metrics = mon_worker_build_metrics();
    char *snapshot = metrics ? cJSON_PrintUnformatted(metrics) : NULL;
    cJSON_Delete(metrics);
    pthread_mutex_lock(&feed_mutex);
    if (snapshot && feed_subscribers && !feed_stopped) {
      if (!feed_snapshot || strcmp(snapshot, feed_snapshot)) {
        free(feed_snapshot);
        feed_snapshot = snapshot;
        snapshot = NULL;
        feed_revision++;
      }
    }
    free(snapshot);
    feed_tick++;
    pthread_cond_broadcast(&feed_changed);
    struct timespec deadline;
    timespec_get(&deadline, TIME_UTC);
    deadline.tv_sec += 5;
    while (!feed_stopped && feed_subscribers) {
      if (pthread_cond_timedwait(&feed_changed, &feed_mutex, &deadline) != 0) break;
    }
  }
  pthread_mutex_unlock(&feed_mutex);
  return NULL;
}

static const char *stream_authorized(worker_stream_t *stream) {
  const char *error = auth_guard(&stream->context);
  if (error) return error;
  if (g_env.tenant_enable) {
    error = db_tenant_valid(stream->context.auth_tenant_id);
    if (error) return error;
  }
  const char *permission = "monitor:resource:list";
  return authz_require(&stream->context, &permission, 1, AUTHZ_OR);
}

static bool stream_disconnected(worker_stream_t *stream) {
  const union MHD_ConnectionInfo *info = MHD_get_connection_info(stream->connection, MHD_CONNECTION_INFO_CONNECTION_FD);
  if (!info || info->connect_fd == MHD_INVALID_SOCKET) return true;
  char byte;
  const int result = recv(info->connect_fd, &byte, 1, MSG_PEEK);
  if (result >= 0) return result == 0;
#ifdef _WIN32
  const int error = WSAGetLastError();
  return error != WSAEWOULDBLOCK && error != WSAEINTR;
#else
  return errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR;
#endif
}

static ssize_t read_worker_stream(void *opaque, uint64_t position, char *buffer, size_t capacity) {
  (void)position;
  worker_stream_t *stream = opaque;
  while (!stream->frame) {
    pthread_mutex_lock(&feed_mutex);
    while (!feed_stopped && stream->tick == feed_tick && (stream->initialized || !feed_snapshot)) {
      struct timespec deadline;
      timespec_get(&deadline, TIME_UTC);
      deadline.tv_sec++;
      pthread_cond_timedwait(&feed_changed, &feed_mutex, &deadline);
      pthread_mutex_unlock(&feed_mutex);
      if (stream_disconnected(stream)) return MHD_CONTENT_READER_END_OF_STREAM;
      pthread_mutex_lock(&feed_mutex);
    }
    const bool stopped = feed_stopped;
    stream->tick = feed_tick;
    const uint64_t revision = feed_revision;
    char *snapshot = !stopped && feed_snapshot && (!stream->initialized || stream->revision != revision) ? strdup(feed_snapshot) : NULL;
    pthread_mutex_unlock(&feed_mutex);
    if (stopped || stream_authorized(stream)) {
      free(snapshot);
      return MHD_CONTENT_READER_END_OF_STREAM;
    }
    if (snapshot) {
      const char *event = stream->initialized ? "patch" : "snapshot";
      const size_t size = strlen(snapshot) + strlen(event) + 32;
      stream->frame = malloc(size);
      if (!stream->frame) { free(snapshot); return MHD_CONTENT_READER_END_WITH_ERROR; }
      snprintf(stream->frame, size, "event: %s\ndata: {\"cluster\":%s}\n\n", event, snapshot);
      free(snapshot);
      stream->revision = revision;
      stream->initialized = true;
    } else if (time(NULL) - stream->last_sent >= 15) {
      stream->frame = strdup(": heartbeat\n\n");
    }
    if (stream->frame) {
      stream->frame_size = strlen(stream->frame);
      stream->frame_offset = 0;
      stream->last_sent = time(NULL);
    }
  }
  size_t count = stream->frame_size - stream->frame_offset;
  if (count > capacity) count = capacity;
  memcpy(buffer, stream->frame + stream->frame_offset, count);
  stream->frame_offset += count;
  if (stream->frame_offset == stream->frame_size) {
    free(stream->frame);
    stream->frame = NULL;
  }
  return (ssize_t)count;
}

static void free_worker_stream(void *opaque) {
  worker_stream_t *stream = opaque;
  pthread_mutex_lock(&feed_mutex);
  if (feed_subscribers) feed_subscribers--;
  if (!feed_subscribers) {
    free(feed_snapshot);
    feed_snapshot = NULL;
  }
  pthread_cond_broadcast(&feed_changed);
  pthread_mutex_unlock(&feed_mutex);
  free((char *)stream->context.authorization);
  free((char *)stream->context.accept_language);
  free((char *)stream->context.tenant_id_hdr);
  free(stream->frame);
  free(stream);
}

enum MHD_Result worker_stream_response(struct MHD_Connection *connection, http_ctx_t *context) {
  if (g_env.tenant_enable) {
    const char *error = db_tenant_valid(context->auth_tenant_id);
    if (error) return http_send_biz_error(connection, context->accept_language, error);
  }
  worker_stream_t *stream = calloc(1, sizeof(*stream));
  if (!stream) return MHD_NO;
  stream->connection = connection;
  stream->context = *context;
  stream->context.authorization = strdup(context->authorization ? context->authorization : "");
  stream->context.accept_language = strdup(context->accept_language ? context->accept_language : "");
  stream->context.tenant_id_hdr = strdup(context->tenant_id_hdr ? context->tenant_id_hdr : "");
  stream->last_sent = time(NULL);
  pthread_mutex_lock(&feed_mutex);
  if (feed_stopped || (!feed_started && pthread_create(&feed_thread, NULL, sample_workers, NULL) != 0)) {
    pthread_mutex_unlock(&feed_mutex);
    free((char *)stream->context.authorization); free((char *)stream->context.accept_language);
    free((char *)stream->context.tenant_id_hdr); free(stream);
    return MHD_NO;
  }
  feed_started = true;
  feed_subscribers++;
  pthread_cond_broadcast(&feed_changed);
  pthread_mutex_unlock(&feed_mutex);
  struct MHD_Response *response = MHD_create_response_from_callback(MHD_SIZE_UNKNOWN, 4096, read_worker_stream, stream, free_worker_stream);
  if (!response) { free_worker_stream(stream); return MHD_NO; }
  MHD_add_response_header(response, "Content-Type", "text/event-stream");
  MHD_add_response_header(response, "Cache-Control", "no-cache, no-transform");
  MHD_add_response_header(response, "X-Accel-Buffering", "no");
  enum MHD_Result result = MHD_queue_response(connection, MHD_HTTP_OK, response);
  MHD_destroy_response(response);
  return result;
}

void worker_stream_stop(void) {
  pthread_mutex_lock(&feed_mutex);
  feed_stopped = true;
  pthread_cond_broadcast(&feed_changed);
  const bool started = feed_started;
  pthread_mutex_unlock(&feed_mutex);
  if (started) pthread_join(feed_thread, NULL);
}

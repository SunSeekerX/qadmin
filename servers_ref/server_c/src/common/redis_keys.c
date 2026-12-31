// Redis key 拼接实现，逐字对齐 NestJS sys_redis_keys.ts
#include "common/redis_keys.h"

#include <stdio.h>

char *rk_admin_token(char *buf, int size, long user_id) {
  snprintf(buf, size, "qadmin:admin:token:%ld", user_id);
  return buf;
}
char *rk_admin_tokens(char *buf, int size, long user_id) {
  snprintf(buf, size, "qadmin:admin:tokens:%ld", user_id);
  return buf;
}
char *rk_admin_session_token(char *buf, int size, long user_id, const char *sid) {
  snprintf(buf, size, RK_ADMIN_SESSION_TOKEN_PREFIX "%ld:%s", user_id, sid);
  return buf;
}
char *rk_admin_version(char *buf, int size, long user_id) {
  snprintf(buf, size, "qadmin:admin:version:%ld", user_id);
  return buf;
}
char *rk_admin_permissions(char *buf, int size, long user_id) {
  snprintf(buf, size, "qadmin:admin:permissions:%ld", user_id);
  return buf;
}
char *rk_admin_role_keys(char *buf, int size, long user_id) {
  snprintf(buf, size, "qadmin:admin:role_keys:%ld", user_id);
  return buf;
}
char *rk_admin_roles(char *buf, int size, long user_id) {
  snprintf(buf, size, "qadmin:admin:roles:%ld", user_id);
  return buf;
}
char *rk_admin_name(char *buf, int size, long user_id) {
  snprintf(buf, size, "qadmin:admin:name:%ld", user_id);
  return buf;
}
char *rk_admin_nick_name(char *buf, int size, long user_id) {
  snprintf(buf, size, "qadmin:admin:nick_name:%ld", user_id);
  return buf;
}
char *rk_admin_dept_id(char *buf, int size, long user_id) {
  snprintf(buf, size, "qadmin:admin:dept_id:%ld", user_id);
  return buf;
}
char *rk_admin_dept_name(char *buf, int size, long user_id) {
  snprintf(buf, size, "qadmin:admin:dept_name:%ld", user_id);
  return buf;
}
char *rk_admin_online(char *buf, int size, long user_id) {
  snprintf(buf, size, "qadmin:admin:online:%ld", user_id);
  return buf;
}
char *rk_admin_online_session(char *buf, int size, long user_id, const char *session_id) {
  snprintf(buf, size, "qadmin:admin:online:%ld:%s", user_id, session_id);
  return buf;
}
char *rk_admin_online_pattern(char *buf, int size, long user_id) {
  snprintf(buf, size, "qadmin:admin:online:%ld:*", user_id);
  return buf;
}
char *rk_admin_login_attempts(char *buf, int size, const char *ip) {
  snprintf(buf, size, "qadmin:admin:login_attempts:%s", ip);
  return buf;
}
char *rk_captcha(char *buf, int size, const char *uuid) {
  snprintf(buf, size, "qadmin:captcha:%s", uuid);
  return buf;
}
char *rk_sys_config(char *buf, int size, const char *config_key) {
  snprintf(buf, size, "qadmin:sys:config:%s", config_key);
  return buf;
}
char *rk_sys_dict(char *buf, int size, const char *dict_type) {
  snprintf(buf, size, "qadmin:sys:dict:%s", dict_type);
  return buf;
}
char *rk_worker_heartbeat(char *buf, int size, const char *worker_id) {
  snprintf(buf, size, "qadmin:worker:%s:heartbeat", worker_id);
  return buf;
}
char *rk_worker_snapshot(char *buf, int size, const char *worker_id, const char *type) {
  snprintf(buf, size, "qadmin:worker:%s:snapshot:%s", worker_id, type);
  return buf;
}
char *rk_cron_window_lock(char *buf, int size, long job_id, long minute_bucket) {
  snprintf(buf, size, "qadmin:lock:cron:%ld:%ld", job_id, minute_bucket);
  return buf;
}
char *rk_cron_run_lock(char *buf, int size, long job_id) {
  snprintf(buf, size, "qadmin:lock:cron:running:%ld", job_id);
  return buf;
}
char *rk_cron_last_tick_minute(char *buf, int size, long job_id) {
  snprintf(buf, size, "qadmin:cron:lastTickMinute:c:%ld", job_id);
  return buf;
}
char *rk_cron_tracker_lock(char *buf, int size, const char *name) {
  snprintf(buf, size, "qadmin:lock:cron:tracker:%s", name);
  return buf;
}

char *rk_admin_throttle(char *buf, int size, const char *scope, const char *ip) {
  snprintf(buf, size, "qadmin:admin:throttle:%s:%s", scope, ip);
  return buf;
}

char *rk_diag_profile_result(char *buf, int size, const char *request_id, const char *worker_id) {
  snprintf(buf, size, "qadmin:diag:profile:result:%s:%s", request_id, worker_id);
  return buf;
}

char *rk_proxy_group_members(char *buf, int size, long group_id) {
  snprintf(buf, size, "qadmin:proxy:group:members:%ld", group_id);
  return buf;
}

char *rk_proxy_health_history(char *buf, int size, long proxy_id) {
  snprintf(buf, size, "qadmin:proxy:health_history:%ld", proxy_id);
  return buf;
}

char *rk_proxy_stress_task(char *buf, int size, const char *task_id) {
  snprintf(buf, size, "qadmin:proxy:stress:task:%s", task_id);
  return buf;
}

char *rk_proxy_stress_progress(char *buf, int size, const char *task_id) {
  snprintf(buf, size, "qadmin:proxy:stress:progress:%s", task_id);
  return buf;
}

char *rk_proxy_stress_stop(char *buf, int size, const char *task_id) {
  snprintf(buf, size, "qadmin:proxy:stress:stop:%s", task_id);
  return buf;
}

// 环境变量单一入口实现，对齐 NestJS env.ts 的 fail-fast 与默认值口径
#include "common/env.h"
#include "common/log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

env_t g_env;

// 取环境变量，缺失返回 fallback（fallback 可为 NULL）
static const char *get_str(const char *key, const char *fallback) {
  const char *v = getenv(key);
  if (v == NULL || v[0] == '\0') return fallback;
  return v;
}

// 取整型环境变量，缺失或非法返回 fallback
static int get_int(const char *key, int fallback) {
  const char *v = getenv(key);
  if (v == NULL || v[0] == '\0') return fallback;
  return atoi(v);
}

// 取布尔：值 == "false" 为 false，否则 true（对齐 NestJS `!== 'false'` 语义）
static bool get_bool_default_true(const char *key) {
  const char *v = getenv(key);
  if (v != NULL && strcmp(v, "false") == 0) return false;
  return true;
}

static void fail_fast(const char *key) {
  log_error("env", "缺少必需配置: %s", key);
  exit(1);
}

void env_load(void) {
  // 进程恒 UTC（对齐全后端：DB 存 UTC，业务时区仅用于显示/日界）
  setenv("TZ", "UTC", 1);
  tzset();

  g_env.app_env = get_str("APP_ENV", "development");
  g_env.is_dev = strcmp(g_env.app_env, "development") == 0;
  g_env.server_port = get_int("SERVER_PORT", 10311);

  g_env.db_host = get_str("DB_HOST", NULL);
  g_env.db_port = get_int("DB_PORT", 3306);
  g_env.db_user = get_str("DB_USER", NULL);
  g_env.db_password = get_str("DB_PASSWORD", "");
  g_env.db_database = get_str("DB_DATABASE", NULL);

  g_env.redis_host = get_str("REDIS_HOST", NULL);
  g_env.redis_port = get_int("REDIS_PORT", 6379);
  g_env.redis_db = get_int("REDIS_DB", 0);
  g_env.redis_password = get_str("REDIS_PASSWORD", "");

  // JWT_SECRET：dev 兜底与 NestJS 完全一致，保证跨端验签
  g_env.jwt_secret = get_str("JWT_SECRET", g_env.is_dev ? "qadmin-dev-shared-jwt-secret" : NULL);
  g_env.token_period = get_int("ADMIN_SESSION_MAX_PERIOD", 0);
  if (g_env.token_period <= 0) g_env.token_period = get_int("TOKEN_PERIOD", 2592000);
  if (g_env.token_period <= 0) g_env.token_period = 2592000;
  if (g_env.token_period < 60) g_env.token_period = 60;
  g_env.session_idle = get_int("ADMIN_SESSION_IDLE_PERIOD", 604800);
  if (g_env.session_idle <= 0) g_env.session_idle = 604800;
  if (g_env.session_idle > g_env.token_period) g_env.session_idle = g_env.token_period;
  g_env.is_demo_env = strcmp(get_str("IS_DEMO_ENV", "false"), "true") == 0;

  // 字段加密密钥：dev 兜底与 NestJS 完全一致，保证跨端解密
  g_env.field_encrypt_key = get_str("FIELD_ENCRYPT_KEY", g_env.is_dev ? "qadmin-dev-field-key" : "");

  g_env.biz_timezone = get_str("BIZ_TIMEZONE", "Asia/Shanghai");
  g_env.tenant_enable = get_bool_default_true("TENANT_ENABLE");
  // common/upload 落盘根（server_c 在 servers_ref/server_c 下，比根级后端多一层 ../）
  g_env.upload_path = get_str("UPLOAD_PATH", "../../server_data/shared/uploads");
  g_env.api_global_prefix = get_str("API_GLOBAL_PREFIX", "/api-c");

  g_env.i18n_enabled = get_bool_default_true("I18N_ENABLED");
  g_env.i18n_default_lang = get_str("I18N_DEFAULT_LANG", "zh-CN");
  g_env.i18n_force_lang = get_str("I18N_FORCE_LANG", NULL);

  // 诊断公开通道默认关闭（对齐 NestJS env.monDiagPublicEnabled === 'true'）
  g_env.mon_diag_public_enabled = strcmp(get_str("MON_DIAG_PUBLIC_ENABLED", "false"), "true") == 0;

  // API 访问日志采集：默认开（对齐 NestJS apiAccessLogEnable）；保留天数 0 表示不清理
  g_env.api_access_log_enable = get_bool_default_true("API_ACCESS_LOG_ENABLE");
  g_env.api_access_log_retention_days = get_int("API_ACCESS_LOG_RETENTION_DAYS", 7);
  g_env.api_error_log_retention_days = get_int("API_ERROR_LOG_RETENTION_DAYS", 30);

  g_env.cors_origins = get_str("CORS_ORIGINS", "");
  g_env.clickhouse_url=get_str("CLICKHOUSE_URL","http://127.0.0.1:8123");
  g_env.clickhouse_user=get_str("CLICKHOUSE_USER","default");
  g_env.clickhouse_password=get_str("CLICKHOUSE_PASSWORD","");
  g_env.clickhouse_database=get_str("CLICKHOUSE_DATABASE",g_env.is_dev?"qadmin_dev":"qadmin");
  g_env.mysql_plugin_dir=get_str("MYSQL_PLUGIN_DIR","");

  // 关键项 fail-fast（对齐 NestJS requiredNonEmpty）
  if (!g_env.db_host) fail_fast("DB_HOST");
  if (!g_env.db_user) fail_fast("DB_USER");
  if (!g_env.db_database) fail_fast("DB_DATABASE");
  if (!g_env.redis_host) fail_fast("REDIS_HOST");
  if (!g_env.jwt_secret) fail_fast("JWT_SECRET");
}

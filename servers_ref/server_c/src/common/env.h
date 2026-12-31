// 环境变量单一入口（对齐 NestJS server/src/common/env.ts）
// 业务代码一律从 g_env 取值，禁止散落 getenv()
// 关键项缺失 fail-fast（env_load 内 exit(1)）

#ifndef QADMIN_ENV_H
#define QADMIN_ENV_H

#include <stdbool.h>

typedef struct {
  const char *app_env;       // APP_ENV
  bool is_dev;               // app_env == "development"
  int server_port;           // SERVER_PORT

  const char *db_host;       // DB_HOST（必填）
  int db_port;               // DB_PORT
  const char *db_user;       // DB_USER（必填）
  const char *db_password;   // DB_PASSWORD（允许空）
  const char *db_database;   // DB_DATABASE（必填）

  const char *redis_host;    // REDIS_HOST（必填）
  int redis_port;            // REDIS_PORT
  int redis_db;              // REDIS_DB
  const char *redis_password;// REDIS_PASSWORD（允许空）

  const char *jwt_secret;    // JWT_SECRET（dev 有默认）
  int token_period;          // 后台会话硬上限（秒）
  int session_idle;          // 空闲窗口（秒）
  bool is_demo_env;

  const char *field_encrypt_key; // FIELD_ENCRYPT_KEY（dev 默认 qadmin-dev-field-key）

  const char *biz_timezone;  // BIZ_TIMEZONE（默认 Asia/Shanghai）
  bool tenant_enable;        // TENANT_ENABLE != "false"
  const char *upload_path;   // UPLOAD_PATH（common/upload 落盘根，默认 ../../server_data/shared/uploads）
  const char *api_global_prefix; // API_GLOBAL_PREFIX（默认 /api-c）

  bool i18n_enabled;         // I18N_ENABLED != "false"
  const char *i18n_default_lang; // I18N_DEFAULT_LANG（默认 zh-CN）
  const char *i18n_force_lang;   // I18N_FORCE_LANG（可空）

  bool mon_diag_public_enabled;  // MON_DIAG_PUBLIC_ENABLED == "true"（诊断公开通道开关）

  bool api_access_log_enable;        // API_ACCESS_LOG_ENABLE != "false"（访问日志采集开关，默认开）
  int api_access_log_retention_days; // API_ACCESS_LOG_RETENTION_DAYS（默认 7，0=不清理）
  int api_error_log_retention_days;  // API_ERROR_LOG_RETENTION_DAYS（默认 30，0=不清理）

  const char *cors_origins;  // CORS_ORIGINS（原始逗号分隔串）
  const char *clickhouse_url,*clickhouse_user,*clickhouse_password,*clickhouse_database;
  const char *mysql_plugin_dir;
} env_t;

extern env_t g_env;

// 读取环境变量、设置进程 TZ=UTC、关键项 fail-fast。进程启动时调用一次
void env_load(void);

#endif

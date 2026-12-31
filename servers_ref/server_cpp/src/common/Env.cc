#include "common/Env.h"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

// 读字符串环境变量，缺失返回 fallback
std::string envStr(const char* key, const std::string& fallback = "") {
  const char* v = std::getenv(key);
  return v ? std::string(v) : fallback;
}

// 读整型环境变量，缺失/非法返回 fallback
int envInt(const char* key, int fallback) {
  const char* v = std::getenv(key);
  if (!v || !*v) return fallback;
  try {
    return std::stoi(v);
  } catch (const std::exception& e) {
    std::cerr << "[env] 配置无效(需要数字): " << key << " value=" << v << '\n';
    std::cerr << e.what() << '\n';
    return fallback;
  }
}

// 读布尔环境变量：默认 true 语义用 "!= false"，默认 false 语义用 "== true"
bool envBoolDefaultTrue(const char* key) { return envStr(key) != "false"; }

// 默认 false 语义：仅显式 "true" 才开
bool envBoolDefaultFalse(const char* key) { return envStr(key) == "true"; }

}  // namespace

const Env& Env::get() {
  static const Env instance = load();
  return instance;
}

Env Env::load() {
  Env e;
  e.appEnv = envStr("APP_ENV", "development");
  e.isDev = e.appEnv == "development";
  e.serverPort = envInt("SERVER_PORT", 9611);
  e.apiGlobalPrefix = envStr("API_GLOBAL_PREFIX");
  e.tokenPeriod = envInt("ADMIN_SESSION_MAX_PERIOD", 0);
  if (e.tokenPeriod <= 0) e.tokenPeriod = envInt("TOKEN_PERIOD", 2592000);
  if (e.tokenPeriod <= 0) e.tokenPeriod = 2592000;
  if (e.tokenPeriod < 60) e.tokenPeriod = 60;
  e.sessionIdle = envInt("ADMIN_SESSION_IDLE_PERIOD", 604800);
  if (e.sessionIdle <= 0) e.sessionIdle = 604800;
  if (e.sessionIdle > e.tokenPeriod) e.sessionIdle = e.tokenPeriod;
  e.isDemoEnv = envBoolDefaultFalse("IS_DEMO_ENV");
  e.bizTimezone = envStr("BIZ_TIMEZONE", "Asia/Shanghai");
  e.tenantEnable = envBoolDefaultTrue("TENANT_ENABLE");

  // dev 默认共享密钥，与 NestJS env.ts 一致才能互验；prod 必须显式配置
  e.jwtSecret = envStr("JWT_SECRET", e.isDev ? "qadmin-dev-shared-jwt-secret" : "");

  // 字段加密密钥：dev 默认与 NestJS env.ts 一致（qadmin-dev-field-key）
  e.fieldEncryptKey = envStr("FIELD_ENCRYPT_KEY", e.isDev ? "qadmin-dev-field-key" : "");

  e.dbHost = envStr("DB_HOST");
  e.mysqlPluginDir = envStr("MYSQL_PLUGIN_DIR");
  e.dbPort = envInt("DB_PORT", 3306);
  e.dbUser = envStr("DB_USER");
  e.dbPassword = envStr("DB_PASSWORD");
  e.dbDatabase = envStr("DB_DATABASE");

  e.redisHost = envStr("REDIS_HOST");
  e.redisPort = envInt("REDIS_PORT", 6379);
  e.redisDb = envInt("REDIS_DB", 0);
  e.redisPassword = envStr("REDIS_PASSWORD");

  e.i18nEnabled = envBoolDefaultTrue("I18N_ENABLED");
  e.i18nDefaultLang = envStr("I18N_DEFAULT_LANG", "zh-CN");
  e.i18nForceLang = envStr("I18N_FORCE_LANG");

  e.corsOrigins = envStr("CORS_ORIGINS");

  e.monDiagPublicEnabled = envBoolDefaultFalse("MON_DIAG_PUBLIC_ENABLED");

  // API 访问日志（对齐 NestJS env.ts）
  e.apiAccessLogEnable = envBoolDefaultTrue("API_ACCESS_LOG_ENABLE");
  e.apiAccessLogRetentionDays = envInt("API_ACCESS_LOG_RETENTION_DAYS", 7);
  e.apiErrorLogRetentionDays = envInt("API_ERROR_LOG_RETENTION_DAYS", 30);

  // 文件上传：本地存储根，servers_ref 下比根级多一层 ../（对齐 server_php uploadPath）
  e.uploadPath = envStr("UPLOAD_PATH", "../../server_data/shared/uploads");

  // ClickHouse 弱依赖：缺失不 fail-fast；DDL 目录 servers_ref 下比根级多一层 ../（对齐 server_php clickhouseDdlDir）
  e.clickhouseUrl = envStr("CLICKHOUSE_URL", "http://localhost:8123");
  e.clickhouseUser = envStr("CLICKHOUSE_USER", "default");
  e.clickhousePassword = envStr("CLICKHOUSE_PASSWORD");
  e.clickhouseDatabase = envStr("CLICKHOUSE_DATABASE", e.isDev ? "qadmin_dev" : "qadmin");
  e.clickhouseDdlDir = envStr("CLICKHOUSE_DDL_DIR", "../../server_data/shared/clickhouse");

  // 关键配置 fail-fast（对齐 NestJS env.ts requiredNonEmpty）
  // dbPassword 允许空（dev 常见），故不在必填列表
  struct Req {
    const char* name;
    const std::string* value;
  };
  const Req required[] = {
      {"DB_HOST", &e.dbHost},     {"DB_USER", &e.dbUser},
      {"DB_DATABASE", &e.dbDatabase}, {"REDIS_HOST", &e.redisHost},
      {"JWT_SECRET", &e.jwtSecret},
  };
  for (const auto& r : required) {
    if (r.value->empty()) {
      std::cerr << "[env] 缺少必需配置: " << r.name << '\n';
      std::exit(1);
    }
  }
  return e;
}

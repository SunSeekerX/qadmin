// 环境变量单一入口（对齐 NestJS server/src/common/env.ts / C# AppConfig）
// 业务代码一律从 Env::get() 取值，禁止散落 getenv()
// 缺关键项 fail-fast（dbHost/dbUser/dbDatabase/redisHost/jwtSecret），与契约一致

#pragma once

#include <string>

class Env {
 public:
  // 单一入口：首次调用读取环境变量并校验，后续返回同一实例
  static const Env& get();

  // ===== App =====
  std::string appEnv;
  bool isDev = false;
  int serverPort = 9611;
  // Drogon 在编译期注册路由，前缀写死在 controller 宏里（默认 /api-cpp，对齐 /api-cs /api-py）
  // 改 API_GLOBAL_PREFIX 需同步改 controllers 宏路径，见 README「已知缺口」
  std::string apiGlobalPrefix;
  int tokenPeriod = 2592000;
  int sessionIdle = 604800;
  bool isDemoEnv = false;
  std::string bizTimezone;
  bool tenantEnable = true;

  // ===== JWT =====
  std::string jwtSecret;

  // ===== 字段加密（AES-256-GCM，对齐 NestJS FIELD_ENCRYPT_KEY）=====
  std::string fieldEncryptKey;

  // ===== Database =====
  std::string dbHost;
  int dbPort = 3306;
  std::string dbUser;
  std::string dbPassword;
  std::string mysqlPluginDir;
  std::string dbDatabase;

  // ===== Redis =====
  std::string redisHost;
  int redisPort = 6379;
  int redisDb = 0;
  std::string redisPassword;

  // ===== i18n =====
  bool i18nEnabled = true;
  std::string i18nDefaultLang;
  std::string i18nForceLang;

  // ===== CORS =====
  std::string corsOrigins;

  // ===== AI 诊断公开通道开关（/monitor/diag/*，默认关闭，对齐 NestJS monDiagPublicEnabled）=====
  bool monDiagPublicEnabled = false;

  // ===== API 访问日志（对齐 NestJS env.ts apiAccessLog*）=====
  bool apiAccessLogEnable = true;          // 默认开启；高并发可 API_ACCESS_LOG_ENABLE=false 关闭
  int apiAccessLogRetentionDays = 7;       // 访问日志保留天数（0=不清理）
  int apiErrorLogRetentionDays = 30;       // 错误日志保留天数（0=不清理）

  // ===== 文件上传（对齐 NestJS UPLOAD_PATH / common/upload UPLOAD_MAX_FILE_SIZE）=====
  std::string uploadPath;                  // 本地存储根（local 存储 basePath 缺省回退此值）

  // ===== ClickHouse（仅分析用，弱依赖；缺失不 fail-fast，对齐 NestJS env.ts CH 段）=====
  std::string clickhouseUrl;
  std::string clickhouseUser;
  std::string clickhousePassword;
  std::string clickhouseDatabase;
  std::string clickhouseDdlDir;

 private:
  Env() = default;
  static Env load();
};

# 环境变量单一入口：业务代码一律从 Env 取值，禁止散落 ENV[...]
# 对齐 NestJS server/src/common/env.ts、PHP app/common/Env.php
# 例外：启动引导（dotenv 加载 .env 本身）、OS 进程身份（PID/HOSTNAME）直接读 ENV
module Env
  module_function

  def app_env = ENV['APP_ENV'] || 'development'
  def dev? = app_env == 'development'
  def prod? = app_env == 'production'
  def demo? = ENV['IS_DEMO_ENV'] == 'true'
  def disable_cron? = ENV['DISABLE_CRON'] == 'true'

  def server_port = (ENV['SERVER_PORT'] || '10011').to_i

  # API 全局前缀：与 NestJS 部署一致（通常 /api 或空）。本端 dev 默认 /api-ruby 避免与其他后端冲突
  def api_global_prefix = ENV['API_GLOBAL_PREFIX'] || '/api-ruby'

  # JWT：dev 兜底与 NestJS/PHP 完全一致（qadmin-dev-shared-jwt-secret），保证开发期跨端验签
  def jwt_secret
    s = ENV['JWT_SECRET']
    return s if s && !s.empty?

    dev? ? 'qadmin-dev-shared-jwt-secret' : ''
  end

  def token_period
    maximum = ENV['ADMIN_SESSION_MAX_PERIOD'].to_i
    [maximum.positive? ? maximum : (ENV['TOKEN_PERIOD'] || '2592000').to_i, 60].max
  end

  def admin_session_idle_period
    idle = ENV['ADMIN_SESSION_IDLE_PERIOD'].to_i
    [idle.positive? ? idle : 604_800, token_period].min
  end

  # 字段级加密密钥（AES-256-GCM）：dev 兜底与 NestJS/PHP 完全一致，保证跨端解密
  def field_encrypt_key
    s = ENV['FIELD_ENCRYPT_KEY']
    return s if s && !s.empty?

    dev? ? 'qadmin-dev-field-key' : ''
  end

  # 多租户总开关，默认开启；TENANT_ENABLE=false 退化为单租户（全部归系统租户 0）
  def tenant_enable? = ENV['TENANT_ENABLE'] != 'false'

  # 业务时区：仅用于显示/日界，进程/存储恒 UTC
  def biz_timezone = ENV['BIZ_TIMEZONE'] || 'Asia/Shanghai'

  # i18n
  def i18n_enabled? = ENV['I18N_ENABLED'] != 'false'
  def i18n_default_lang = ENV['I18N_DEFAULT_LANG'] || 'zh-CN'
  def i18n_force_lang = ENV['I18N_FORCE_LANG']

  # CORS 允许 Origin 列表（逗号分隔）
  def cors_origins = (ENV['CORS_ORIGINS'] || '').split(',').map(&:strip).reject(&:empty?)

  # Database
  def db_host = ENV['DB_HOST']
  def db_port = (ENV['DB_PORT'] || '3306').to_i
  def db_user = ENV['DB_USER']
  def db_password = ENV['DB_PASSWORD'] || ''
  def db_database = ENV['DB_DATABASE']

  # Redis
  def redis_host = ENV['REDIS_HOST']
  def redis_port = (ENV['REDIS_PORT'] || '6379').to_i
  def redis_db = (ENV['REDIS_DB'] || '0').to_i
  def redis_password = ENV['REDIS_PASSWORD'] || ''

  # ClickHouse（仅分析用，弱依赖）：URL 为空或查询失败时监控页降级 connected:false，不阻塞启动
  def clickhouse_url = ENV['CLICKHOUSE_URL'] || ''
  def clickhouse_user = ENV['CLICKHOUSE_USER'] || 'default'
  def clickhouse_password = ENV['CLICKHOUSE_PASSWORD'] || ''
  def clickhouse_database = ENV['CLICKHOUSE_DATABASE'] || ''
  # DDL 文件目录：缺省按 cwd 推算 server_data/shared/clickhouse（参考实现下沉一层用 ../../）
  def clickhouse_ddl_dir = ENV['CLICKHOUSE_DDL_DIR'] || File.expand_path('../../../../server_data/shared/clickhouse', __dir__)

  # 性能诊断公开通道（AI 持 diag key 免登录访问 /monitor/diag/*）：默认关闭，未开时端点 404
  def mon_diag_public_enabled? = ENV['MON_DIAG_PUBLIC_ENABLED'] == 'true'

  # 文件上传目录（infra/file 本地存储缺省落盘点 + common/upload 共享卷）：缺省按 cwd 推算共享卷
  def upload_path = ENV['UPLOAD_PATH'] || File.expand_path('../../../../server_data/shared/uploads', __dir__)

  # API 访问日志开关，默认开启；高并发可设 API_ACCESS_LOG_ENABLE=false 关闭（对齐 NestJS）
  def api_access_log_enable? = ENV['API_ACCESS_LOG_ENABLE'] != 'false'
  # 访问日志保留天数（清理 cron 用），0=关闭清理
  def api_access_log_retention_days = (ENV['API_ACCESS_LOG_RETENTION_DAYS'] || '7').to_i
  # 错误日志保留天数，0=关闭清理
  def api_error_log_retention_days = (ENV['API_ERROR_LOG_RETENTION_DAYS'] || '30').to_i

  # 关键配置 fail-fast（缺关键项直接退出，禁止兜底）；db_password 允许空
  REQUIRED_NON_EMPTY = %w[DB_HOST DB_USER DB_DATABASE REDIS_HOST].freeze

  def validate!
    missing = REQUIRED_NON_EMPTY.select { |k| ENV[k].nil? || ENV[k].empty? }
    unless missing.empty?
      warn "[env] 缺少必需配置: #{missing.join(', ')}"
      exit 1
    end
    if jwt_secret.empty?
      warn '[env] 缺少必需配置: JWT_SECRET（生产环境必填）'
      exit 1
    end
  end
end

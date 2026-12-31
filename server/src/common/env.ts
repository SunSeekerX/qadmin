import { Logger } from '@nestjs/common'
import { Between, FindOperator, LessThanOrEqual, MoreThanOrEqual } from 'typeorm'

import { DateTime, luxonFrom } from './libs'

const positiveSeconds = (raw: string | undefined) => {
  const value = Number(raw)
  return Number.isSafeInteger(value) && value > 0 ? value : 0
}
const adminSessionMaxPeriod = Math.max(60, positiveSeconds(process.env.ADMIN_SESSION_MAX_PERIOD) || positiveSeconds(process.env.TOKEN_PERIOD) || 2592000)

// Env
export const env = {
 appRelease: process.env.APP_RELEASE || "",
  appEnv: process.env.APP_ENV,
  isDev: process.env.APP_ENV === 'development',
  disableCron: process.env.DISABLE_CRON === 'true',
  serverPort: parseInt(process.env.SERVER_PORT || '3456', 10),
  isDemoEnv: process.env.IS_DEMO_ENV === 'true',
  // 多租户总开关，默认开启；设 TENANT_ENABLE=false 退化为单租户（全部归系统租户 0，不做隔离）
  tenantEnable: process.env.TENANT_ENABLE !== 'false',
  // API 访问日志开关，默认开启；高并发可设 API_ACCESS_LOG_ENABLE=false 关闭
  apiAccessLogEnable: process.env.API_ACCESS_LOG_ENABLE !== 'false',
  // API 访问日志保留天数（定时清理用，默认 7 天；设 0 关闭访问日志清理）
  apiAccessLogRetentionDays: parseInt(process.env.API_ACCESS_LOG_RETENTION_DAYS || '7', 10),
  // API 错误日志保留天数（定时清理用，默认 30 天；设 0 关闭错误日志清理）
  apiErrorLogRetentionDays: parseInt(process.env.API_ERROR_LOG_RETENTION_DAYS || '30', 10),
  // 上传落盘根目录：缺省对齐 file_config 本地存储种子的 basePath，main.ts 据此挂载 /upload 静态托管
  uploadPath: process.env.UPLOAD_PATH || '../server_data/shared/uploads',
  apiGlobalPrefix: process.env.API_GLOBAL_PREFIX,
  isOpenDoc: process.env.IS_OPEN_DOC === 'true',
  tokenPeriod: adminSessionMaxPeriod,
  adminSessionIdlePeriod: Math.min(adminSessionMaxPeriod, positiveSeconds(process.env.ADMIN_SESSION_IDLE_PERIOD) || 604800),
  httpLogStyle: process.env.HTTP_LOG_STYLE as 'compact' | 'httpie' | 'bordered' | 'off' | undefined,
  // 日志模式：compact(简约:网络请求最多3行) | verbose(详细:完整边框与请求/响应体)
  logMode: process.env.LOG_MODE as 'compact' | 'verbose' | undefined,
  // 日志级别（LOG_LEVEL 有值就只开该级别，否则默认 log/warn/error，对齐 llysc）
  logLevel: process.env.LOG_LEVEL || '',
  // 全局请求追踪（诊断用，REQUEST_TRACE=true 启用）
  requestTrace: process.env.REQUEST_TRACE === 'true',
  // WebSocket 网关开关（WEBSOCKET_ENABLE=true 启用）
  websocketEnable: process.env.WEBSOCKET_ENABLE === 'true',
  // 第三方 IP 地理定位：显式开启才向 HTTPS 服务发送用户公网 IP
  ipLocationEnable: process.env.IP_LOCATION_ENABLE === 'true',

  // CORS 允许的 Origin 列表（逗号分隔）。dev 默认反射任意 Origin 便于本地联调；
  // 非 dev 必须显式配置 CORS_ORIGINS，未配置则不放行任何跨域 Origin（仅同源可用）
  corsOrigins: (process.env.CORS_ORIGINS || '').split(',').map((o) => o.trim()).filter(Boolean),
  // Only these reverse proxies may supply the browser-facing HTTPS protocol/address.
  trustedProxyRanges: (process.env.TRUSTED_PROXY_RANGES || 'loopback').split(',').map(value => value.trim()).filter(Boolean),

  // i18n 国际化：默认按 Accept-Language 协商语言
  // I18N_ENABLED=false 关闭协商，固定用 i18nDefaultLang（只服务中国大陆时设 false 即全程中文）
  // I18N_FORCE_LANG 强制锁定某语言（即使 enabled），优先级高于协商
  i18nEnabled: process.env.I18N_ENABLED !== 'false',
  i18nDefaultLang: process.env.I18N_DEFAULT_LANG || 'zh-CN',
  i18nForceLang: process.env.I18N_FORCE_LANG,

  // 业务时区：dev 日志时间戳、前端提交的业务时区时间字符串 → UTC 转换、formatBizTime 显示均使用此值
  // 默认 Asia/Shanghai；部署到其他时区改此环境变量即可，DB 始终存 UTC
  bizTimezone: process.env.BIZ_TIMEZONE || 'Asia/Shanghai',

  // JWT
  jwtSecret: process.env.JWT_SECRET || (process.env.APP_ENV === 'development' ? 'qadmin-dev-shared-jwt-secret' : ''),

  // 字段加密密钥（启用 encryptedColumn 的敏感字段时必填）
  fieldEncryptKey: process.env.FIELD_ENCRYPT_KEY || (process.env.APP_ENV === 'development' ? 'qadmin-dev-field-key' : ''),

  // 全局限流（每 IP）：窗口 ttl(ms) 与窗口内上限 limit；dev/测试可在 .env 调高避免 compare 高频请求触发 429
  throttleTtl: parseInt(process.env.THROTTLE_TTL || '60000', 10),
  throttleLimit: parseInt(process.env.THROTTLE_LIMIT || '120', 10),

  // Database
  dbType: process.env.DB_TYPE || 'mysql',
  dbHost: process.env.DB_HOST,
  dbPort: parseInt(process.env.DB_PORT || '3306', 10),
  dbUser: process.env.DB_USER,
  dbPassword: process.env.DB_PASSWORD,
  dbDatabase: process.env.DB_DATABASE,
  dbSynchronize: process.env.DB_SYNCHRONIZE === 'true',
  dbLogging: process.env.DB_LOGGING === 'true',

  // Redis
  isUsingRedis: process.env.IS_USING_REDIS === 'true',
  redisHost: process.env.REDIS_HOST,
  redisPort: parseInt(process.env.REDIS_PORT || '6379', 10),
  redisDb: process.env.REDIS_DB || '0',
  redisPassword: process.env.REDIS_PASSWORD || '',
  // Redis 慢命令日志阈值（redis_timing.hook）
  redisSlowThresholdMs: parseInt(process.env.REDIS_SLOW_THRESHOLD_MS || '50', 10),
  redisSlowPipelineTotalMs: parseInt(process.env.REDIS_SLOW_PIPELINE_TOTAL_MS || '200', 10),
  // AI 诊断公开通道(/monitor/diag/*) 开关，默认关闭——免登录拉生产内部状态/触发 CPU 采样，须显式开启
  monDiagPublicEnabled: process.env.MON_DIAG_PUBLIC_ENABLED === 'true',

  // ClickHouse（仅分析用，弱依赖）：缺失时不 fail-fast，启动探活失败也继续，业务不依赖其查询结果
  // [人工决策-2026-06-20 17:26:57] 引入 ClickHouse（仅分析用，弱依赖），推翻 CLAUDE.md「本项目无 ClickHouse」
  clickhouseUrl: process.env.CLICKHOUSE_URL,
  clickhouseUser: process.env.CLICKHOUSE_USER,
  clickhousePassword: process.env.CLICKHOUSE_PASSWORD,
  clickhouseDatabase: process.env.CLICKHOUSE_DATABASE,
  clickhouseDdlDir: process.env.CLICKHOUSE_DDL_DIR,
}

// 关键配置 fail-fast
// dbPassword 允许空字符串（开发环境常见）
const requiredNonEmpty = ['dbHost', 'dbUser', 'dbDatabase', 'redisHost', 'jwtSecret'] as const
const requiredNumeric = ['dbPort', 'redisPort'] as const
const envLogger = new Logger('Env')
for (const key of requiredNonEmpty) {
  if (!env[key]) {
    envLogger.error(`[env] 缺少必需配置: ${key}`)
    process.exit(1)
  }
}
for (const key of requiredNumeric) {
  if (isNaN(env[key])) {
    envLogger.error(`[env] 配置无效(需要数字): ${key}`)
    process.exit(1)
  }
}

// [人工决策-2026-06-28 01:56:06] 进程 TZ 在代码层强制 UTC（修订 00:24:44 的“仅删除”决策）：原 `= env.bizTimezone` 把进程钉到业务时区，使 MySQL datetime 按业务时区写入而非 UTC；仅删除则非 dev 启动路径(start/start:prod)在非 UTC 主机上仍会回退本地时区，故改为显式 UTC，覆盖所有启动路径、不依赖宿主机或各脚本各自设 TZ
// 后端进程/存储恒 UTC（绝对时刻按 UTC 存）；业务时区只在两处显式体现：显示（CustomLogger 的 Intl timeZone、前端 luxon utcToBiz）与日界（@Cron 带 timeZone、日期范围筛选转 UTC）；@Cron 跟随进程 TZ 的旧理由已失效——TZ 敏感的 @Cron 均显式传 timeZone
process.env.TZ = 'UTC'

// 格式化业务时区时间（默认 Asia/Shanghai，通过 BIZ_TIMEZONE 环境变量可配置）
export const formatBizTime = (date?: Date | string | number) =>
  luxonFrom(date).setZone(env.bizTimezone).toFormat('yyyy-MM-dd HH:mm:ss')

// 业务时区时间串 → UTC「起点」串：parse(bizTz)→UTC（纯日期→当天 00:00:00，datetime→原样）；非法格式返回 null（站点不写该条件，对齐 Go/Rust 解析失败即跳过）
const bizBeginToUtc = (s: string): string | null => {
  const dt = DateTime.fromSQL(s, { zone: env.bizTimezone })
  return dt.isValid ? dt.toUTC().toFormat('yyyy-MM-dd HH:mm:ss') : null
}

// 业务时区时间串 → UTC「闭区间终点」串：纯日期(len<=10)→当天 23:59:59、datetime→原样，配 Between/<= 右闭；DST 安全(endOf 按 zone 算)；非法格式返回 null
const bizEndInclusiveToUtc = (s: string): string | null => {
  const dt = DateTime.fromSQL(s, { zone: env.bizTimezone })
  if (!dt.isValid) return null
  return (s.trim().length <= 10 ? dt.endOf('day') : dt).toUTC().toFormat('yyyy-MM-dd HH:mm:ss')
}

// 业务时区「日期范围」→ TypeORM where 操作符（begin/end 各自可选）：纯日期查整天、datetime 精确、单边可用、右闭区间、DST 安全；非法格式与缺失同等跳过该端，两端皆无返回 undefined（站点不写该条件）
export const bizDateRangeWhere = (begin?: string, end?: string): FindOperator<string> | undefined => {
  const lo = begin ? bizBeginToUtc(begin) : null
  const hi = end ? bizEndInclusiveToUtc(end) : null
  if (lo && hi) return Between(lo, hi)
  if (lo) return MoreThanOrEqual(lo)
  if (hi) return LessThanOrEqual(hi)
  return undefined
}

// 业务时区时间字符串(YYYY-MM-DD HH:mm:ss / ISO) → UTC Date(前端提交的业务时区时间统一转换入口)
export const parseBizTime = (s: string): Date => {
  const d = DateTime.fromSQL(s, { zone: env.bizTimezone })
  return (d.isValid ? d : DateTime.fromISO(s, { zone: env.bizTimezone })).toJSDate()
}

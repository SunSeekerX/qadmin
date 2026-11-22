// 前端环境变量单一入口：所有 import.meta.env 只在此读取，业务代码从 env 取值
// 对应后端 server/src/common/env.ts；Vite 构建期把 import.meta.env.VITE_* 静态内联，集中读取不影响替换
export const isDevelopment = import.meta.env.DEV
export const loadPerformanceDebugPanel = import.meta.env.DEV ? () => import('../components/performance_debug_panel.vue') : null
export const env = {
  appEnv: import.meta.env.VITE_APP_ENV,
  performanceProject: import.meta.env.VITE_FRONTEND_PERFORMANCE_PROJECT || 'qadmin',
  performanceEndpoint: import.meta.env.VITE_FRONTEND_PERFORMANCE_ENDPOINT || '',
  performanceEnabled: import.meta.env.VITE_FRONTEND_PERFORMANCE !== 'false',
  // Vite 内置
  isDev: import.meta.env.DEV,
  isProd: import.meta.env.PROD,
  mode: import.meta.env.MODE,

  // 站点
  siteName: import.meta.env.VITE_SITE_NAME,
  siteThemes: import.meta.env.VITE_SITE_THEMES,
  siteDefaultTheme: import.meta.env.VITE_SITE_DEFAULT_THEME,
  siteBadge: import.meta.env.VITE_SITE_BADGE,

  // 多租户总开关，默认开启（VITE_APP_TENANT_ENABLE=false 退化单租户）
  tenantEnable: import.meta.env.VITE_APP_TENANT_ENABLE !== 'false',

  // 接口与 WebSocket
  baseApi: import.meta.env.VITE_APP_BASE_API,
  wsUrl: import.meta.env.VITE_APP_WS_URL,

  // 业务时区（默认 Asia/Shanghai，改此环境变量即全局切换；lib.js luxon 默认时区据此）
  bizTimezone: import.meta.env.VITE_BIZ_TIMEZONE || 'Asia/Shanghai',

  // 版本
  appVersion: import.meta.env.VITE_APP_VERSION,
  buildHash: import.meta.env.VITE_BUILD_HASH,
  buildTime: import.meta.env.VITE_BUILD_TIME,
}

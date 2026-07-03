// 后端注册表 — 运行时切换 NestJS / Go / Rust / PHP / Python / Java / Kotlin / C# 后端(多后端同库共存，API 前缀不同)
// 开发环境走 vite 代理路径(见 vite.config.js server.proxy)，生产走 nginx 反代前缀
import { ref } from 'vue'

import { storage, SysKeys } from '@/shared/libs/storage/index.js'
import { env } from '@/shared/libs/env.js'

// nest(默认后端)路径走 env(VITE_APP_BASE_API)，与原有行为完全一致：dev=/dev-api、test=/test-api、prod=/api
// 其余后端(go/rust/php/py/java/kotlin/cs)为开发期多后端对照：dev 走 vite 代理(见 vite.config.js)，prod 需 nginx 反代同名前缀
// wsPath: dev 环境 vite 代理用的 WS 路径，prod 需 nginx 对应配置
// swaggerUrl: 统一走同源相对路径代理(Kotlin/C# swagger 在 vite 有去前缀代理条目)
export const BACKEND_OPTIONS = [
  { id: 'nest', label: 'NestJS', path: env.baseApi, color: '#e0234e', wsPath: '/ws', swaggerUrl: '/swagger-ui/index.html' },
  { id: 'go', label: 'Go', path: '/api-go', color: '#00ADD8', wsPath: '/ws-go' },
  { id: 'rust', label: 'Rust', path: '/api-rust', color: '#DEA584', wsPath: '/ws-rust' },
  { id: 'php', label: 'PHP', path: '/api-php', color: '#777BB4', swaggerUrl: '/api-php/swagger-ui' },
  { id: 'py', label: 'Python', path: '/api-py', color: '#3776AB', swaggerUrl: '/api-py/swagger-ui' },
  { id: 'java', label: 'Java', path: '/api-java', color: '#F89820' },
  { id: 'kotlin', label: 'Kotlin', path: '/api-kotlin', color: '#7F52FF', wsPath: '/ws-kotlin', swaggerUrl: '/api-kotlin/swagger-ui/index.html' },
  { id: 'cs', label: 'C#', path: '/api-cs', color: '#512BD4', wsPath: '/ws-cs', swaggerUrl: '/api-cs/swagger/index.html' },
]

export const backendId = ref(storage.get(SysKeys.backendChoice, 'nest'))
export const customUrl = ref(storage.get(SysKeys.backendCustomUrl, ''))

export const setBackendId = (id) => {
  backendId.value = id
  storage.set(SysKeys.backendChoice, id)
}

export const setCustomUrl = (url) => {
  customUrl.value = (url || '').trim().replace(/\/+$/, '')
  if (customUrl.value) storage.set(SysKeys.backendCustomUrl, customUrl.value)
  else storage.remove(SysKeys.backendCustomUrl)
}

// request.js 把它作为 createHttp 的 baseURL(函数形式，每次请求实时求值，切换后端无需刷新)
export const getBaseApi = () => {
  if (customUrl.value) return customUrl.value
  const backend = BACKEND_OPTIONS.find((b) => b.id === backendId.value) || BACKEND_OPTIONS[0]
  return backend.path
}

// 后端延迟测速 — 全局响应式状态，下拉打开或定时轮询时刷新
export const latencyMap = ref({})
const PING_INTERVAL = 30_000
const PING_TIMEOUT = 5_000

// 探活用各后端通用的公开 GET：登录验证码图片(无需鉴权，nest/go/php 均实现)
const pingOne = async (baseUrl) => {
  const start = performance.now()
  try {
    const res = await fetch(`${baseUrl}/captchaImage`, { method: 'GET', mode: 'cors', cache: 'no-store', signal: AbortSignal.timeout(PING_TIMEOUT) })
    if (!res.ok) return -1
    return Math.round(performance.now() - start)
  } catch {
    return -1
  }
}

const getPingUrl = (backend) => backend.path

let pendingRefresh = null
export const refreshLatency = () => {
  if (pendingRefresh) return pendingRefresh
  pendingRefresh = (async () => {
    const results = {}
    const tasks = BACKEND_OPTIONS.map(async (backend) => {
      results[backend.id] = await pingOne(getPingUrl(backend))
    })
    if (customUrl.value) tasks.push(pingOne(customUrl.value).then((ms) => { results['custom'] = ms }))
    await Promise.all(tasks)
    latencyMap.value = results
  })().finally(() => { pendingRefresh = null })
  return pendingRefresh
}

export const formatLatency = (ms) => {
  if (ms === undefined) return ''
  if (ms === -1) return '超时'
  return `${ms}ms`
}

export const latencyColor = (ms) => {
  if (ms === undefined || ms === -1) return '#909399'
  if (ms < 100) return '#67C23A'
  if (ms < 300) return '#E6A23C'
  return '#F56C6C'
}

let pingTimer = null
export const startPingLoop = () => {
  if (pingTimer) return
  refreshLatency()
  pingTimer = setInterval(refreshLatency, PING_INTERVAL)
}

export const stopPingLoop = () => {
  if (!pingTimer) return
  clearInterval(pingTimer)
  pingTimer = null
}

const currentBackend = () => BACKEND_OPTIONS.find((b) => b.id === backendId.value) || BACKEND_OPTIONS[0]

// 当前后端的 WebSocket 代理路径（null 表示不支持）
export const getWsPath = () => {
  if (customUrl.value) return '/ws'
  return currentBackend().wsPath || null
}

// 当前后端的 Swagger UI 路径（null 表示不支持）
export const getSwaggerUrl = () => {
  if (customUrl.value) return null
  return currentBackend().swaggerUrl || null
}

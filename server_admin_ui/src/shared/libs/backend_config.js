// 后端注册表 — 运行时切换 12 个同构后端(多后端同库共存，API 前缀不同)
// 开发环境走 vite 代理路径(见 vite.config.js server.proxy)，生产走 nginx 反代前缀(见 nginx.conf.example)
// admin 与 client 各持一套后端选择(见下面两个分区)：运维视角与访客视角互不干扰
import { ref } from 'vue'

import { storage, SysKeys } from '@/shared/libs/storage/index.js'
import { env } from '@/shared/libs/env.js'

// nest(默认后端)路径走 env(VITE_APP_BASE_API)：dev=/dev-api、test=/test-api、prod=/api
// 其余 11 端为多后端对照：dev 走 vite 代理(见 vite.config.js)，prod 走 nginx 反代同名前缀(见 nginx.conf.example)
// wsPath: dev 环境 vite 代理用的 WS 路径，prod 需 nginx 对应配置；未列 wsPath 的后端不支持 WebSocket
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
  { id: 'ruby', label: 'Ruby', path: '/api-ruby', color: '#CC342D' },
  { id: 'swift', label: 'Swift', path: '/api-swift', color: '#F05138' },
  { id: 'cpp', label: 'C++', path: '/api-cpp', color: '#00599C' },
  { id: 'c', label: 'C', path: '/api-c', color: '#A8B9CC' },
]

// ========== admin 端 ==========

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

// ========== client 端 ==========
// client 站点(isay 等)与 admin 后台各持一套后端选择：admin 是运维视角(挨个验证 12 端功能进度)，
// client 是访客视角(挑延迟低的用)，共用一个 key 会让访客在 isay 切后端顺手改掉运维正在调试的那一端。
// 首次升级一次性迁移：client 专属 key 不存在时从原共享 key 拷一份并落盘，此后彻底解耦
const migrateClientKey = (clientDef, sharedDef, fallback) => {
  if (storage.has(clientDef)) return storage.get(clientDef, fallback)
  const inherited = storage.get(sharedDef, fallback)
  storage.set(clientDef, inherited)
  return inherited
}

export const clientBackendId = ref(migrateClientKey(SysKeys.clientBackendChoice, SysKeys.backendChoice, 'nest'))
export const clientCustomUrl = ref(migrateClientKey(SysKeys.clientBackendCustomUrl, SysKeys.backendCustomUrl, ''))

export const setClientBackendId = (id) => {
  clientBackendId.value = id
  storage.set(SysKeys.clientBackendChoice, id)
}

export const setClientCustomUrl = (url) => {
  clientCustomUrl.value = (url || '').trim().replace(/\/+$/, '')
  if (clientCustomUrl.value) storage.set(SysKeys.clientBackendCustomUrl, clientCustomUrl.value)
  else storage.remove(SysKeys.clientBackendCustomUrl)
}

export const getClientBaseApi = () => {
  if (clientCustomUrl.value) return clientCustomUrl.value
  const backend = BACKEND_OPTIONS.find((b) => b.id === clientBackendId.value) || BACKEND_OPTIONS[0]
  return backend.path
}

// ========== 后端延迟测速 ==========

// 全局响应式状态，下拉打开或定时轮询时刷新。键 = 后端 id，另有 custom(admin 自定义)/clientCustom(client 自定义)
export const latencyMap = ref({})
const PING_INTERVAL = 30_000
const PING_TIMEOUT = 5_000

// 探活用 12 端均实现的公开 GET /check-captcha-required(无鉴权、无副作用、响应体极小)。
// 有意不用 /captchaImage：那是真生成一张验证码图并写一条 Redis key，12 端 × 30 秒轮询会持续产生
// 垃圾 key 与无用的图片流量，探活只需要「这台还在不在」
const pingOne = async (baseUrl) => {
  const start = performance.now()
  try {
    const res = await fetch(`${baseUrl}/check-captcha-required`, { method: 'GET', mode: 'cors', cache: 'no-store', signal: AbortSignal.timeout(PING_TIMEOUT) })
    if (!res.ok) return -1
    return Math.round(performance.now() - start)
  } catch {
    return -1
  }
}

const getPingUrl = (backend) => backend.path

let pendingRefresh = null
// 在途去重：多个 switcher 实例(后台导航栏/登录页/client 控件坞)并发调用只打一轮 ping。
// 注意去重复用的是「已经在飞」的那一轮——它可能早于调用者关心的时刻发出(见 refreshLatencyFresh)
export const refreshLatency = () => {
  if (pendingRefresh) return pendingRefresh
  pendingRefresh = (async () => {
    const results = {}
    const tasks = BACKEND_OPTIONS.map(async (backend) => {
      results[backend.id] = await pingOne(getPingUrl(backend))
    })
    // 迁移会把 admin 自定义地址复制给 client，两者常相同：同一 URL 只 ping 一次，结果同时写入两个键
    if (customUrl.value) {
      tasks.push(pingOne(customUrl.value).then((ms) => {
        results['custom'] = ms
        if (clientCustomUrl.value === customUrl.value) results['clientCustom'] = ms
      }))
    }
    if (clientCustomUrl.value && clientCustomUrl.value !== customUrl.value) {
      tasks.push(pingOne(clientCustomUrl.value).then((ms) => { results['clientCustom'] = ms }))
    }
    await Promise.all(tasks)
    latencyMap.value = results
  })().finally(() => { pendingRefresh = null })
  return pendingRefresh
}

// 故障蒙层专用：保证拿到的是「本次调用之后才发出的」一轮结果，不复用在途的旧轮。
// refreshLatency 的在途去重会把一轮**早于故障发生(甚至早于用户点「立即重试」)**的 ping 结果当成本轮探测——
// 那一轮可能是后端还活着时发出的，据此收起蒙层会把用户放回一个后端仍然挂着的页面。
// 实现：若有在途轮先等它落地(不浪费已发出的请求)，再无条件发起新一轮
export const refreshLatencyFresh = async () => {
  if (pendingRefresh) await pendingRefresh.catch(() => {})
  return refreshLatency()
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

// 引用计数：同一页多个消费方(client 控件坞 + 故障蒙层、admin 导航栏 + 登录页)共享一个循环，最后一个卸载才停
let pingTimer = null
let pingRefCount = 0
export const startPingLoop = () => {
  pingRefCount++
  if (pingTimer) return
  refreshLatency()
  pingTimer = setInterval(refreshLatency, PING_INTERVAL)
}

export const stopPingLoop = () => {
  pingRefCount = Math.max(0, pingRefCount - 1)
  if (pingRefCount > 0) return
  if (!pingTimer) return
  clearInterval(pingTimer)
  pingTimer = null
}

// ========== WebSocket / Swagger(仅 admin 端消费) ==========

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

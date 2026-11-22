export interface ApiAccessExemption { method: string; path: string }
export interface ApiAccessConfig {
  enabled: boolean
  thresholdMs: number
  ignoreStreams: boolean
  exemptions: ApiAccessExemption[]
}

export const defaultApiAccessConfig = (): ApiAccessConfig => ({
  enabled: true, thresholdMs: 2000, ignoreStreams: true,
  exemptions: [
    { method: 'GET', path: '/monitor/diagnostics/cpu-profile' },
    { method: 'GET', path: '/monitor/diag/cpu-profile' },
  ],
})

export const apiAccessMethods = ['GET', 'POST', 'PUT', 'PATCH', 'DELETE', 'HEAD', 'OPTIONS']
let activeConfig = defaultApiAccessConfig()
let activePrefix = '/api'
let patterns = activeConfig.exemptions.map((rule) => rule.path.split('*'))

const matchesPath = (parts: string[], path: string): boolean => {
  if (parts.length === 1) return path === parts[0]
  const first = parts[0]
  const last = parts[parts.length - 1]
  if (!path.startsWith(first) || !path.endsWith(last)) return false
  let position = first.length
  const end = path.length - last.length
  for (let partIndex = 1; partIndex < parts.length - 1; partIndex++) {
    const part = parts[partIndex]
    const index = path.indexOf(part, position)
    if (index < 0 || index + part.length > end) return false
    position = index + part.length
  }
  return position <= end
}

export const apiAccessText = (value: string, limit: number): string => {
  const bytes = Buffer.from(value)
  if (bytes.length <= limit) return value
  let end = limit
  while (end > 0 && (bytes[end] & 0xc0) === 0x80) end--
  return bytes.subarray(0, end).toString('utf8')
}

export const apiAccessPath = (value: string, prefix = activePrefix): string => {
  let path = value.split('?', 1)[0]
  const configured = prefix.startsWith('/') ? prefix : `/${prefix}`
  for (const candidate of [configured, '/api-go', '/api-nest', '/api']) {
    if (candidate && (path === candidate || path.startsWith(`${candidate}/`))) {
      path = path.slice(candidate.length)
      break
    }
  }
  return apiAccessText(path === '' ? '/' : path, 512)
}

export const apiAccessRoute = (route: string): string => route.split('/').map((part) => part.startsWith(':') ? ':id' : part).join('/')
export const apiAccessMatchedRoute = (route: string): string => apiAccessRoute(route).split('/').map((part) => part.startsWith('*') ? '*' : part).join('/')

export const validateApiAccessConfig = (config: ApiAccessConfig): ApiAccessConfig => {
  if (typeof config.enabled !== 'boolean' || typeof config.ignoreStreams !== 'boolean' ||
    !Number.isInteger(config.thresholdMs) || config.thresholdMs < 1 || config.thresholdMs > 4294967295 ||
    !Array.isArray(config.exemptions) || config.exemptions.length > 100) {
    throw new Error('阈值须为 1 到 4294967295 毫秒,豁免规则最多 100 条')
  }
  const exemptions = config.exemptions.map((rule, index) => {
    if (!rule || (!apiAccessMethods.includes(rule.method) && rule.method !== '*') ||
      typeof rule.path !== 'string' || !rule.path.startsWith('/') || Buffer.byteLength(rule.path) > 512 || /[?\r\n\t ]/.test(rule.path)) {
      throw new Error(`第 ${index + 1} 条豁免规则无效:请选择请求方法,路径须以 / 开头且不含参数或空格`)
    }
    return { method: rule.method, path: apiAccessRoute(rule.path) }
  })
  return { enabled: config.enabled, thresholdMs: config.thresholdMs, ignoreStreams: config.ignoreStreams, exemptions }
}

export const applyApiAccessConfig = (input: ApiAccessConfig, prefix: string): ApiAccessConfig => {
  const config = validateApiAccessConfig(input)
  patterns = config.exemptions.map((rule) => rule.path.split('*'))
  activeConfig = config
  activePrefix = prefix
  return config
}

export const getApiAccessConfig = (): ApiAccessConfig => activeConfig

export const classifyApiAccess = (method: string, path: string, route: string, duration: number, stream: boolean) => {
  if (activeConfig.ignoreStreams && stream) return { slow: false, exemption: 'stream' }
  const index = activeConfig.exemptions.findIndex((rule, index) =>
    (rule.method === '*' || rule.method === method) && (matchesPath(patterns[index], path) || matchesPath(patterns[index], route)),
  )
  if (index >= 0) {
    const rule = activeConfig.exemptions[index]
    return { slow: false, exemption: `${rule.method} ${rule.path}` }
  }
  return { slow: activeConfig.enabled && duration >= activeConfig.thresholdMs, exemption: '' }
}


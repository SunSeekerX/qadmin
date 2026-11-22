// 浏览器遥测是非可信输入;两端规则与共享契约保持一致.
export const FRONTEND_METRICS = ['LCP', 'INP', 'CLS', 'FCP', 'TTFB', 'route_ready', 'action', 'http', 'longtask', 'loaf', 'dom_nodes', 'vue_components'] as const
export type FrontendMetric = typeof FRONTEND_METRICS[number]
export interface FrontendConfig {
  enabled: boolean
  projects: Array<{ id: string; name: string; enabled: boolean; origins: string[] }>
  alerts: { enabled: boolean; minSamples: number; windowMinutes: number; consecutiveWindows: number; thresholds: Partial<Record<FrontendMetric, number>> }
}
export interface FrontendEvent {
  id: string; occurredAt: number; updatedAt: number; metric: FrontendMetric; value: number
  sampleClass: 'baseline' | 'diagnostic'; sampleRate: number; route: string; action: string
  device: string; browser: string; pageSize: number; durationParts: Record<string, number>
  attribution: Record<string, string | number | boolean>; requestId: string; traceId: string; status: number; capabilities: string[]
}
export interface FrontendBatch {
  project: string; app: string; environment: string; release: string; sessionId: string; events: FrontendEvent[]
}
export const defaultFrontendConfig = (): FrontendConfig => ({
  enabled: true, projects: [{ id: 'qadmin', name: 'qadmin', enabled: true, origins: [] }],
  alerts: { enabled: true, minSamples: 20, windowMinutes: 15, consecutiveWindows: 2, thresholds: { INP: 200, LCP: 2500, CLS: 0.1, route_ready: 2000, action: 1000, http: 2000 } },
})
const object = (value: unknown, label: string): Record<string, unknown> => {
  if (!value || typeof value !== 'object' || Array.isArray(value)) throw new Error(label + ' 必须是对象')
  return value as Record<string, unknown>
}
const text = (value: unknown, label: string, max: number, empty = false): string => {
  if (typeof value !== 'string' || (!empty && !value.length) || Buffer.byteLength(value) > max || /[\u0000-\u001f\u007f]/.test(value)) throw new Error(label + ' 无效')
  return value
}
const identifier = (value: unknown, label: string, max: number, empty = false): string => {
  const result = text(value, label, max, empty)
  if (result && !/^[A-Za-z0-9][A-Za-z0-9_.:-]*$/.test(result)) throw new Error(label + ' 格式无效')
  return result
}
const number = (value: unknown, label: string, min: number, max: number, integer = false): number => {
  if (typeof value !== 'number' || !Number.isFinite(value) || value < min || value > max || integer && !Number.isInteger(value)) throw new Error(label + ' 无效')
  return value
}
const boolean = (value: unknown, label: string): boolean => {
  if (typeof value !== 'boolean') throw new Error(label + ' 无效')
  return value
}
export const frontendOrigin = (value: string): string => {
  const url = new URL(value)
  if (!['http:', 'https:'].includes(url.protocol) || url.username || url.password || url.pathname !== '/' || url.search || url.hash) throw new Error('来源必须是 HTTP(S) Origin')
  return url.origin
}
export const validateFrontendConfig = (input: unknown): FrontendConfig => {
  const value = object(input, '配置'), alerts = object(value.alerts, '告警配置')
  if (!Array.isArray(value.projects) || !value.projects.length || value.projects.length > 32) throw new Error('项目数量须为 1-32')
  const ids = new Set<string>()
  const projects = value.projects.map(raw => {
    const row = object(raw, '项目'), id = identifier(row.id, '项目 ID', 64)
    if (ids.has(id)) throw new Error('项目 ID 重复')
    ids.add(id)
    if (!Array.isArray(row.origins) || row.origins.length > 20) throw new Error('来源最多 20 个')
    return { id, name: text(row.name, '项目名称', 128), enabled: boolean(row.enabled, '项目开关'), origins: [...new Set(row.origins.map(origin => frontendOrigin(text(origin, '来源', 256))))] }
  })
  const thresholds: FrontendConfig['alerts']['thresholds'] = {}
  for (const [metric, threshold] of Object.entries(object(alerts.thresholds, '阈值'))) {
    if (!FRONTEND_METRICS.includes(metric as FrontendMetric)) throw new Error('指标无效')
    thresholds[metric] = number(threshold, '阈值', 0.000001, 86400000)
  }
  return { enabled: boolean(value.enabled, '采集开关'), projects, alerts: {
    enabled: boolean(alerts.enabled, '告警开关'), minSamples: number(alerts.minSamples, '最少样本', 2, 100000, true),
    windowMinutes: number(alerts.windowMinutes, '告警窗口', 5, 60, true), consecutiveWindows: number(alerts.consecutiveWindows, '连续窗口', 2, 4, true), thresholds,
  } }
}
const metadata = (input: unknown, numeric: boolean): Record<string, string | number | boolean> => {
  if (input == null) return {}
  const value = object(input, '附加信息'), entries = Object.entries(value)
  if (entries.length > (numeric ? 12 : 16)) throw new Error('附加信息字段过多')
  const result = Object.create(null) as Record<string, string | number | boolean>
  for (const [key, item] of entries) {
    identifier(key, '附加信息字段', 64)
    if (numeric) result[key] = number(item, '分段耗时', 0, 86400000)
    else if (typeof item === 'number') result[key] = number(item, '附加数值', -86400000, 86400000)
    else if (typeof item === 'boolean') result[key] = item
    else result[key] = text(item, '附加文本', 256, true)
  }
  if (Buffer.byteLength(JSON.stringify(result)) > 4096) throw new Error('附加信息过长')
  return result
}
export const validateFrontendBatch = (input: unknown, now = Date.now()): FrontendBatch => {
  const value = object(input, '上报')
  if (Buffer.byteLength(JSON.stringify(value)) > 65536) throw new Error('上报超过 64 KiB')
  if (!Array.isArray(value.events) || !value.events.length || value.events.length > 50) throw new Error('上报事件须为 1-50 条')
  const batch: FrontendBatch = {
    project: identifier(value.project, '项目', 64), app: identifier(value.app, '入口', 32), environment: identifier(value.environment, '环境', 32),
    release: text(value.release, '版本', 128, true), sessionId: identifier(value.sessionId, '会话', 128), events: [],
  }
  const eventIds = new Set<string>()
  batch.events = value.events.map(raw => {
    const row = object(raw, '事件'), id = identifier(row.id, '事件 ID', 128)
    if (eventIds.has(id)) throw new Error('同批事件 ID 重复')
    eventIds.add(id)
    const occurredAt = number(row.occurredAt, '发生时间', now - 29 * 86400000, now + 60000, true)
    const updatedAt = number(row.updatedAt, '更新时间', occurredAt, now + 60000, true)
    if (!FRONTEND_METRICS.includes(row.metric as FrontendMetric)) throw new Error('指标无效')
    if (typeof row.sampleClass !== 'string' || !['baseline', 'diagnostic'].includes(row.sampleClass)) throw new Error('采样类别无效')
    if (typeof row.device !== 'string' || !['desktop', 'mobile', 'tablet', 'unknown'].includes(row.device)) throw new Error('设备无效')
    const route = text(row.route, '路由', 256)
    if (!route.startsWith('/') || /[?#]/.test(route)) throw new Error('路由不能含查询参数或 hash')
    const capabilities = row.capabilities ?? []
    if (!Array.isArray(capabilities) || capabilities.length > 20) throw new Error('浏览器能力无效')
    return {
      id, occurredAt, updatedAt, metric: row.metric as FrontendMetric, value: number(row.value, '指标值', 0, 86400000),
      sampleClass: row.sampleClass as FrontendEvent['sampleClass'], sampleRate: number(row.sampleRate, '采样率', Number.MIN_VALUE, 1), route,
      action: identifier(row.action ?? '', '操作', 128, true), device: String(row.device), browser: identifier(row.browser, '浏览器', 32),
      pageSize: number(row.pageSize ?? 0, '分页大小', 0, 1000, true), durationParts: metadata(row.durationParts, true) as Record<string, number>,
      attribution: metadata(row.attribution, false), requestId: identifier(row.requestId ?? '', '请求 ID', 128, true), traceId: identifier(row.traceId ?? '', '追踪 ID', 128, true),
      status: number(row.status ?? 0, '状态码', 0, 65535, true), capabilities: capabilities.map(capability => text(capability, '浏览器能力', 64)),
    }
  })
  return batch
}

export const frontendOriginAllowed = (config: FrontendConfig, projectId: string, origin: string, ownOrigin: string): boolean => {
  const project = config.projects.find(row => row.id === projectId)
  if (!config.enabled || !project?.enabled) return false
  try {
    const normalized = frontendOrigin(origin)
    return project.origins.length ? project.origins.includes(normalized) : normalized === frontendOrigin(ownOrigin)
  } catch { return false }
}

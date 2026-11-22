export const metrics = [
  { value: 'INP', label: '交互响应 INP', unit: 'ms' },
  { value: 'LCP', label: '主要内容 LCP', unit: 'ms' },
  { value: 'CLS', label: '布局偏移 CLS', unit: '' },
  { value: 'FCP', label: '首次绘制 FCP', unit: 'ms' },
  { value: 'TTFB', label: '首字节 TTFB', unit: 'ms' },
  { value: 'route_ready', label: '页面就绪', unit: 'ms' },
  { value: 'action', label: '业务操作', unit: 'ms' },
  { value: 'http', label: '请求耗时', unit: 'ms' },
  { value: 'longtask', label: '长任务', unit: 'ms' },
  { value: 'loaf', label: '慢动画帧', unit: 'ms' },
  { value: 'dom_nodes', label: 'DOM 节点', unit: '个' },
  { value: 'vue_components', label: 'Vue 组件', unit: '个' },
]
export const devices = [{ value: 'desktop', label: '电脑' }, { value: 'mobile', label: '手机' }, { value: 'tablet', label: '平板' }, { value: 'unknown', label: '未知设备' }]
export const times = [{ value: 1, label: '1 小时' }, { value: 6, label: '6 小时' }, { value: 24, label: '24 小时' }, { value: 168, label: '7 天' }, { value: 720, label: '30 天' }, { value: 2160, label: '90 天' }, { value: 4320, label: '180 天' }]
export const thresholdMetrics = metrics.filter((item) => ['INP', 'LCP', 'CLS', 'route_ready', 'action', 'http'].includes(item.value))
export const defaultThresholds = { INP: 200, LCP: 2500, CLS: 0.1, route_ready: 2000, action: 1000, http: 2000 }
export const metricLabel = (metric) => metrics.find((item) => item.value === metric)?.label ?? metric
export const metricUnit = (metric) => metrics.find((item) => item.value === metric)?.unit ?? ''
export const deviceLabel = (device) => devices.find((item) => item.value === device)?.label ?? device
export const appLabel = (app) => ({ admin: '管理后台', client: '用户端' })[app] ?? (app || '未提供')
export const pageSizeLabel = (value) => value == null ? '未提供' : Number(value) === 0 ? '未指定' : `${value} 行`
export const errorRateText = (value) => value == null || value === '' || !Number.isFinite(Number(value)) ? '-' : `${Number((Number(value) * 100).toFixed(2))}%`
export const parsePageSizeFilter = (value) => {
  if (value == null || value === '') return undefined
  const result = Number(value)
  if (!Number.isInteger(result) || result < 0 || result > 1000) throw new Error('记录的页大小须为 0-1000 的整数,留空查询全部')
  return result
}
export const metricText = (value, metric) => {
  if (value == null || value === '' || !Number.isFinite(Number(value))) return '-'
  const digits = metric === 'CLS' ? 5 : ['dom_nodes', 'vue_components'].includes(metric) ? 0 : 2
  return `${Number(Number(value).toFixed(digits)).toLocaleString('en-US', { maximumFractionDigits: digits })}${metricUnit(metric) ? ' ' + metricUnit(metric) : ''}`
}
export const compareValue = (current, baseline) => {
  if (current == null || baseline == null || !Number.isFinite(Number(current)) || !Number.isFinite(Number(baseline)) || Number(baseline) === 0) return null
  return (Number(current) - Number(baseline)) / Number(baseline) * 100
}
export const defaultFilters = () => ({ project: 'qadmin', app: '', environment: 'production', hours: 24, route: '', action: '', metric: 'INP', release: '', device: '', browser: '', pageSize: undefined })

// 同一配置仅作编辑副本;新增项目的可读名称与采集标识分别维护.
export const configDraft = (config) => ({
  enabled: config.enabled,
  projects: config.projects.map((project) => ({ ...project, originsText: project.origins.join('\n') })),
  alerts: { ...config.alerts, thresholds: { ...config.alerts.thresholds } },
})
export const configPayload = (form) => ({
  enabled: form.enabled,
  projects: form.projects.map(({ id, name, enabled, originsText }) => ({ id: id.trim(), name: name.trim(), enabled, origins: [...new Set(originsText.split(/\r?\n/).map((item) => item.trim()).filter(Boolean))] })),
  alerts: { ...form.alerts, thresholds: { ...form.alerts.thresholds } },
})
export const validateConfig = (config) => {
  if (!config.projects.length || config.projects.length > 32) return '项目数量须为 1-32'
  const ids = new Set()
  for (const project of config.projects) {
    if (!/^[a-zA-Z0-9][a-zA-Z0-9_.:-]{0,63}$/.test(project.id)) return '项目标识须为 1-64 位字母、数字或 _ . : -,首位为字母或数字'
    if (ids.has(project.id)) return `项目标识重复: ${project.id}`
    ids.add(project.id)
    if (!project.name) return '请填写项目名称'
    if (project.origins.length > 20) return '每个项目最多设置 20 个来源'
    for (const origin of project.origins) {
      try { if (!['http:', 'https:'].includes(new URL(origin).protocol) || new URL(origin).origin !== origin) return '来源须为完整 HTTP(S) Origin,不含路径、末尾斜杠或查询参数' }
      catch { return '来源地址无效,示例: https://example.com' }
    }
  }
  for (const [key, min, max, label] of [['minSamples', 2, 100000, '样本数'], ['windowMinutes', 5, 60, '窗口分钟数'], ['consecutiveWindows', 2, 4, '连续窗口数']]) {
    if (!Number.isInteger(config.alerts[key]) || config.alerts[key] < min || config.alerts[key] > max) return `${label}须为 ${min}-${max} 的整数`
  }
  if (Object.values(config.alerts.thresholds).some((value) => !Number.isFinite(value) || value <= 0)) return '告警阈值须为大于 0 的数字'
  return ''
}

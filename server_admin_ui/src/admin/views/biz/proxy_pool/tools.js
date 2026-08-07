import { copyToClipboard } from '@/admin/libs/modal.js'

// 格式化成功率
export const formatSuccessRate = (total, success) => {
  const t = Number(total)
  const s = Number(success)
  if (!t || t === 0) return '-'
  return ((s / t) * 100).toFixed(1) + '%'
}

// 格式化延迟
export const formatLatency = (ms) => {
  if (!ms || ms === 0) return '-'
  if (ms >= 1000) return (ms / 1000).toFixed(1) + 's'
  return ms + 'ms'
}

// 格式化数字
export const formatNumber = (num) => {
  if (!num) return '0'
  if (num >= 1e6) return (num / 1e6).toFixed(1) + 'M'
  if (num >= 1e3) return (num / 1e3).toFixed(1) + 'K'
  return num.toString()
}

// 代理状态映射
export const ProxyStatus = {
  ENABLED: 1,
  DISABLED: 2,
  FAULT: 3,
}

export const ProxyStatusMap = {
  [ProxyStatus.ENABLED]: { label: '启用', type: 'success' },
  [ProxyStatus.DISABLED]: { label: '禁用', type: 'info' },
  [ProxyStatus.FAULT]: { label: '故障', type: 'danger' },
}

// 代理等级映射
export const TierMap = {
  1: { label: '金牌', type: 'warning', color: '#f59e0b' },
  2: { label: '银牌', type: 'info', color: '#9ca3af' },
  3: { label: '铜牌', type: 'info', color: '#d97706' },
}

// 熔断器状态映射
export const CircuitStateMap = {
  closed: { label: '正常', type: 'success' },
  open: { label: '熔断', type: 'danger' },
  half_open: { label: '半开', type: 'warning' },
}

// 格式化权重
export const formatWeight = (weight) => {
  if (weight === undefined || weight === null) return '-'
  return String(weight)
}

// 错误类型映射
export const ErrorTypeMap = {
  timeout: { label: '超时', color: '#f59e0b' },
  '429': { label: '429限流', color: '#ef4444' },
  '5xx': { label: '5xx错误', color: '#dc2626' },
  connect: { label: '连接失败', color: '#9333ea' },
  other: { label: '其他', color: '#6b7280' },
}

// 时间范围映射
export const TimeRangeMap = {
  '1h': '最近1小时',
  '6h': '最近6小时',
  '24h': '最近24小时',
  '7d': '最近7天',
}

// 切换来源映射
export const SwitchSourceMap = {
  sticky: { label: '粘性', type: 'info' },
  kiro: { label: 'Kiro', type: 'warning' },
  claude_auth: { label: 'Claude Auth', type: 'info' },
  retry: { label: '重试', type: 'danger' },
}

// 复制到剪贴板（空值不写入，避免把界面占位符复制成 "undefined"/"null"）
// [人工决策-2026-08-05 10:52:31] 复制实现收口到 admin/libs/modal.js 的 copyToClipboard（底层 shared/libs/clipboard.js）：
// 原先此处直接裸调 navigator.clipboard.writeText，不走 execCommand 兜底、也不识别内嵌页权限失败，
// 与新的统一入口构成「同一能力两个实现」。本函数保留只为不改两个调用方的签名
export const copy = (val) => {
  if (val == null || val === '') return
  copyToClipboard(String(val), { silent: true })
}

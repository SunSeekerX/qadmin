import { formatThousands } from './number_format.js'

const statusTones = { success: 'success', succeeded: 'success', completed: 'success', complete: 'success', active: 'success', ready: 'success', healthy: 'success', ok: 'success', running: 'warning', starting: 'warning', stopping: 'warning', idle: 'muted',
    error: 'danger', failed: 'danger', failure: 'danger', rejected: 'danger', blocked: 'danger', invalid: 'danger', revoked: 'muted',
    pending: 'warning', queued: 'warning', processing: 'warning', waiting: 'warning', retrying: 'warning', refunded: 'warning', refunding: 'warning',
  cancelled: 'muted', canceled: 'muted', disabled: 'muted', stopped: 'muted', expired: 'muted', inactive: 'muted', unknown: 'muted' }

// 数字状态须由业务先映射;字符串使用已有业务状态,HTTP 状态单独声明.
export const tableStatusTone = (value) => {
  const text = String(value ?? '').trim()
  if (Object.hasOwn(statusTones, text.toLowerCase())) return statusTones[text.toLowerCase()]
  if (/失败|错误|异常|驳回|拒绝|封禁|封锁|失效|吊销|冲突|不可用|不正常/.test(text)) return 'danger'
  if (/未支付|未付款|未完成|不完整|待|等待|处理中|进行中|运行中|启动中|停止中|排队中|退款中|已退款|重试|超时|冷却|准备中|跟踪中/.test(text)) return 'warning'
  if (/取消|撤回|撤销|停用|禁用|停止|关闭|不适用|未提供|未安装|未装|未启用|未接管|未知|未确认|缺失/.test(text)) return 'muted'
  if (/成功|完成|正常|可用|启用|在线|就绪|已支付|已付款|已加额|已开票|已保存|已安装|已装|通过|有效|已解决|正在使用/.test(text)) return 'success'
  return 'muted'
}

export const tableValueClass = (kind, value) => {
  const text = String(value ?? '').trim()
  if (!text || /^(?:-|--|未知|未提供|未填写(?:完整)?|未查询|未记录|暂无数据)$/.test(text)) return 'table-value-muted'
  if (kind === 'status') return `table-value-${tableStatusTone(text)}`
  if (kind === 'http-status') {
    const status = Number(text)
    return `table-value-${status >= 500 ? 'danger' : status >= 400 ? 'warning' : status >= 200 && status < 300 ? 'success' : status >= 300 && status < 400 ? 'count' : 'muted'}`
  }
  if (kind === 'money' && /^(?:[A-Z]{3}\s*|[$¥€£]\s*)?-\d/.test(text)) return 'table-value-danger'
  return `table-value-${kind}`
}

export const tableValueDisplay = (kind, value) => {
  if (value == null || value === '') return '--'
  return kind !== 'status' && kind !== 'http-status' && /^-?\d+(?:\.\d+)?$/.test(String(value)) ? formatThousands(value) : String(value)
}

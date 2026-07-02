// 日志脱敏：按字段名 denylist 递归打码请求参数，防密码/第三方密钥写入操作日志、API 访问/错误日志
// 与 sensitive.ts(按 @Sensitive 标注脱敏响应出参)不同，这里按字段名兜底脱敏日志入参，命中即整值替换

// 命中即认为敏感：密码/密钥/令牌/盐/凭据等
const SENSITIVE_FIELD_PATTERN = /pass|pwd|secret|token|apikey|accesskey|secretkey|privatekey|salt|credential|authorization/i

const SCRUB_MASK = '***'

// 递归克隆并打码，命中 denylist 的字段整值替换为掩码；返回新对象，不改原始 request 数据
export const scrubSensitiveData = (data: any, seen = new WeakSet()): any => {
  if (data === null || data === undefined || typeof data !== 'object') return data
  if (seen.has(data)) return data
  seen.add(data)
  if (Array.isArray(data)) return data.map((item) => scrubSensitiveData(item, seen))
  const result: Record<string, any> = {}
  for (const key of Object.keys(data)) {
    if (SENSITIVE_FIELD_PATTERN.test(key)) result[key] = SCRUB_MASK
    else result[key] = scrubSensitiveData(data[key], seen)
  }
  return result
}

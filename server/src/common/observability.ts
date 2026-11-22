import { createHash } from 'node:crypto'

export type ObservabilityCategory = 'application' | 'access' | 'environment' | 'layout'

const traceSuffix = ' ?[(]trace: [A-Za-z0-9._:-]{1,128}[)]$'
const traceSuffixPattern = new RegExp(traceSuffix)

export const capObservabilityText = (value: unknown, limit: number): string => {
  const bytes = Buffer.from(String(value ?? ''))
  if (bytes.length <= limit) return bytes.toString()
  let end = limit
  while (end > 0 && (bytes[end] & 0xc0) === 0x80) end--
  return bytes.subarray(0, end).toString()
}

export const observabilityPath = (value: unknown): string => {
  const raw = capObservabilityText(value, 1024)
  if (!raw) return ''
  try {
    return capObservabilityText(new URL(raw, 'http://observability.invalid').pathname, 512)
  } catch {
    return capObservabilityText(raw.split(/[?#]/, 1)[0], 512)
  }
}

export const observabilityCategory = (type: string, status: number, code: number, message: string): ObservabilityCategory => {
  if (type === 'layout_warning' || message.startsWith('ResizeObserver loop')) return 'layout'
  const effectiveStatus = status >= 400 ? status : code
  if (effectiveStatus === 408 || [502, 503, 504, 521, 522, 523, 524, 525, 526, 529].includes(effectiveStatus)) return 'environment'
  if (effectiveStatus >= 400 && effectiveStatus < 500 || effectiveStatus === 601) return 'access'
  if (effectiveStatus === 0 && ['api_error', 'network_error', 'timeout_error'].includes(type)) return 'environment'
  return 'application'
}

export const observabilityFingerprint = (
  source: string, type: string, method: string, path: string, status: number, code: number, message: string, stack: string,
): string => {
  const normalizedPath = path.replace(/^\/api(?:-go|-nest|-rust)?\//, '/').split('/').map((part) => /^\d+$/.test(part) ? ':id' : part).join('/')
  const normalizedMessage = message.replace(/[ \t\r\n]+/g, ' ').replace(/^[\s\u0085]+|[\s\u0085]+$/g, '').replace(traceSuffixPattern, '')
  const stackLines = stack.split('\n').slice(0, 5)
  if (stack.startsWith('goroutine ')) {
    stackLines[0] = 'goroutine'
    for (let index = 1; index < stackLines.length; index++) stackLines[index] = stackLines[index].replace(/0x[0-9a-fA-F]+/g, '0x...')
  }
  return createHash('sha256').update([
    source, type, method.toUpperCase(), normalizedPath, String(status), String(code), normalizedMessage,
    stackLines.join('\n'),
  ].join('\n')).digest('hex').slice(0, 32)
}

export const observabilityEventHash = (event: { eventId?: string; sessionId?: string; clientRequestId?: string; type?: string; path?: string; status?: number }): string => {
  const identity = event.eventId
    ? ['id', event.eventId]
    : event.clientRequestId
      ? ['request', event.sessionId ?? '', event.clientRequestId, event.type ?? '', event.path ?? '', String(event.status ?? 0)]
      : []
  return identity.length ? createHash('sha256').update(identity.join('\n')).digest('hex') : ''
}

// 存量行在读侧派生,不改历史数据.与 Go 的表达式逐字对齐.
export const OBSERVABILITY_CATEGORY_SQL = "if(category != '', category, multiIf(error_type = 'layout_warning' OR startsWith(message, 'ResizeObserver loop'), 'layout', if(status_code >= 400, status_code, business_code) IN (408,502,503,504,521,522,523,524,525,526,529), 'environment', if(status_code >= 400, status_code, business_code) >= 400 AND if(status_code >= 400, status_code, business_code) < 500 OR if(status_code >= 400, status_code, business_code) = 601, 'access', error_type IN ('api_error','network_error','timeout_error') AND if(status_code >= 400, status_code, business_code) = 0, 'environment', 'application'))"
const trimCharsSql = "concat(char(9,10,11,12,13,32),unhex('c285c2a0e19a80e28080e28081e28082e28083e28084e28085e28086e28087e28088e28089e2808ae280a8e280a9e280afe2819fe38080efbbbf'))"
const messageSql = "replaceRegexpAll(replaceRegexpAll(message,concat('[ ',char(9),char(10),char(13),']+'),' '),concat('^['," + trimCharsSql + ",']+|['," + trimCharsSql + ",']+$'),'')"
const traceSuffixSql = "concat(' ?[(]trace: [A-Za-z0-9._:-]',char(123),'1,128',char(125),'[)]$')"
const normalizedMessageSql = "replaceRegexpOne(" + messageSql + "," + traceSuffixSql + ",'')"
const normalizedPathSql = "arrayStringConcat(arrayMap(part -> if(match(part,'^[0-9]+$'),':id',part),splitByChar('/',replaceRegexpOne(path,'^/api(-go|-nest|-rust)?/','/'))),'/')"
const stackLinesSql = "arraySlice(splitByChar(char(10),stack),1,5)"
const normalizedStackSql = "arrayStringConcat(arrayMap((line,index) -> if(startsWith(stack,'goroutine '),if(index=1,'goroutine',replaceRegexpAll(line,'0x[0-9a-fA-F]+','0x...')),line)," + stackLinesSql + ",arrayEnumerate(" + stackLinesSql + ")),char(10))"
const canonicalFingerprintSql = "substring(lower(hex(SHA256(concat(source,char(10),error_type,char(10),upper(method),char(10)," + normalizedPathSql + ",char(10),toString(status_code),char(10),toString(business_code),char(10)," + normalizedMessageSql + ",char(10)," + normalizedStackSql + ")))),1,32)"
export const OBSERVABILITY_FINGERPRINT_SQL = "if(event_id != '' AND NOT match(" + messageSql + "," + traceSuffixSql + "),fingerprint," + canonicalFingerprintSql + ")"

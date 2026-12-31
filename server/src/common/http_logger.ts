import { logMessageColumns } from './custom_logger'
import { Logger } from '@nestjs/common'
import * as kleur from 'kleur'

import { env } from './env'
import { scrubSensitiveData } from './log_scrub'

// ========== 类型 ==========

export interface HttpLogRequest {
  method: string
  url: string
  headers?: Record<string, string> | Headers | HeadersInit
  body?: string | object
}

export interface HttpLogResponse {
  status: number
  headers?: Record<string, string> | Headers
  body?: string | object
  durationMs?: number
}

// ========== 风格与模式解析 ==========

type LogStyle = 'compact' | 'httpie' | 'bordered'

export const BRIEF_TERMINAL_COLS = 120
export const briefHttpHeaderCols = (): number => logMessageColumns('HTTP', BRIEF_TERMINAL_COLS)
export const BRIEF_OUTBOUND_BODY_MAX_COLS = 115 // 第 2/3 行独立起行 "  => " / "  <= " 占 5 列, 5 + 115 = 120 列
export const briefInterceptorAccessCols = (): number => logMessageColumns('LogInterceptor', BRIEF_TERMINAL_COLS)
export const briefInterceptorBodyCols = (): number => briefInterceptorAccessCols() - 3

const normalizedLogMode = (): string => String(env.logMode ?? '').trim().toLowerCase()
const normalizedHttpLogStyle = (): string => String(env.httpLogStyle ?? '').trim().toLowerCase()

// isCompactLogMode 与 Go logger.IsCompactMode 逐字对齐:
// 显式 LOG_MODE=compact 启用;显式 LOG_MODE=verbose 关闭;未设 LOG_MODE 时仅 HTTP_LOG_STYLE=compact 视为简约,向下兼容既有配置与测试.
export const isCompactLogMode = (): boolean => {
  const mode = normalizedLogMode()
  if (mode === 'compact') return true
  if (mode === 'verbose') return false
  return normalizedHttpLogStyle() === 'compact'
}

export const getActiveLogMode = (): 'compact' | 'verbose' => (isCompactLogMode() ? 'compact' : 'verbose')

const getActiveStyle = (): LogStyle | null => {
  const style = normalizedHttpLogStyle()
  if (style === 'off') return null
  if (style === 'compact') return 'compact'
  if (isCompactLogMode()) {
    if (!env.isDev && style === '') return null
    return 'compact'
  }
  if (style === 'httpie' || style === 'bordered') return style
  return env.isDev ? 'httpie' : null
}

export const getActiveHttpLogStyle = (): 'off' | LogStyle => getActiveStyle() ?? 'off'

export const getLogModeSummary = (): string => {
  const level = String(env.logLevel || 'log').trim()
  const mode = getActiveLogMode()
  const httpStyle = getActiveHttpLogStyle()
  const rawStyle = normalizedHttpLogStyle()
  if (mode === 'compact') {
    const hint = '改 LOG_MODE=verbose 切详细'
    if (rawStyle === 'bordered' || rawStyle === 'httpie') {
      return `compact (LOG_LEVEL=${level}, http=${httpStyle}, 详细风格=${rawStyle}; ${hint})`
    }
    return `compact (LOG_LEVEL=${level}, http=${httpStyle}; ${hint})`
  }
  return `verbose (LOG_LEVEL=${level}, http=${httpStyle}; 改 LOG_MODE=compact 切简约)`
}

export const isHttpLogEnabled = (): boolean => getActiveStyle() !== null
const httpLog = new Logger('HTTP')

// ========== Header 工具 ==========

const headersToRecord = (headers?: Record<string, string> | Headers | HeadersInit): Record<string, string> => {
  if (!headers) return {}
  if (headers instanceof Headers) {
    const result: Record<string, string> = {}
    headers.forEach((v, k) => { result[k] = v })
    return result
  }
  if (Array.isArray(headers)) {
    const result: Record<string, string> = {}
    for (const [k, v] of headers) result[k] = v
    return result
  }
  return headers as Record<string, string>
}

// header 脱敏：复用 log_scrub denylist 命中 authorization/secret/token 等，额外覆盖 cookie（denylist 未含）
const SCRUB_HEADER_EXTRA = /cookie/i
const scrubHeaders = (headers: Record<string, string>): Record<string, string> => {
  const scrubbed = scrubSensitiveData(headers) as Record<string, string>
  const result: Record<string, string> = {}
  for (const [k, v] of Object.entries(scrubbed)) {
    result[k] = SCRUB_HEADER_EXTRA.test(k) ? '***' : v
  }
  return result
}

// ========== Body 格式化 ==========

const isBinaryContentType = (ct: string): boolean => {
  const lower = ct.toLowerCase()
  return (
    lower.startsWith('image/') ||
    lower.startsWith('audio/') ||
    lower.startsWith('video/') ||
    lower.startsWith('application/octet-stream') ||
    lower.startsWith('application/vnd.amazon.eventstream') ||
    lower.startsWith('application/pdf') ||
    lower.startsWith('application/zip')
  )
}

const hasControlChars = (text: string): boolean => {
  for (let i = 0; i < text.length; i++) {
    const code = text.charCodeAt(i)
    if ((code < 32 && code !== 9 && code !== 10 && code !== 13) || code === 127) return true
  }
  return false
}

const formatByteSize = (n: number): string => {
  if (n < 1024) return `${n}B`
  if (n < 1024 * 1024) return `${(n / 1024).toFixed(1)}KB`
  return `${(n / (1024 * 1024)).toFixed(1)}MB`
}

const collapseSingleLine = (text: string): string => {
  let out = ''
  let prevSpace = false
  for (let i = 0; i < text.length; i++) {
    const code = text.charCodeAt(i)
    if (code === 10 || code === 13 || code === 9 || code === 32) {
      if (!prevSpace && out.length > 0) {
        out += ' '
        prevSpace = true
      }
      continue
    }
    if (code < 32 || code === 127) continue
    out += text[i]
    prevSpace = false
  }
  return out.trim()
}

const ANSI_RE = /\x1b\[[0-9;]*m/g

const codePointDisplayWidth = (cp: number): number => {
  if (cp < 32 || cp === 127) return 0
  if (
    (cp >= 0x0300 && cp <= 0x036f) ||
    (cp >= 0x1ab0 && cp <= 0x1aff) ||
    (cp >= 0x1dc0 && cp <= 0x1dff) ||
    (cp >= 0x200b && cp <= 0x200f) ||
    (cp >= 0x20d0 && cp <= 0x20ff) ||
    (cp >= 0xfe00 && cp <= 0xfe0f) ||
    (cp >= 0xfe20 && cp <= 0xfe2f)
  ) {
    return 0
  }
  if (
    (cp >= 0x1100 && cp <= 0x115f) ||
    cp === 0x2329 ||
    cp === 0x232a ||
    (cp >= 0x2e80 && cp <= 0x303e) ||
    (cp >= 0x3040 && cp <= 0xa4cf) ||
    (cp >= 0xac00 && cp <= 0xd7a3) ||
    (cp >= 0xf900 && cp <= 0xfaff) ||
    (cp >= 0xfe10 && cp <= 0xfe19) ||
    (cp >= 0xfe30 && cp <= 0xfe6f) ||
    (cp >= 0xff00 && cp <= 0xff60) ||
    (cp >= 0xffe0 && cp <= 0xffe6) ||
    (cp >= 0x2600 && cp <= 0x27bf) ||
    (cp >= 0x1f000 && cp <= 0x1faff) ||
    (cp >= 0x20000 && cp <= 0x3fffd)
  ) {
    return 2
  }
  return 1
}

export const displayWidth = (text: string): number => {
  const plain = text.replace(ANSI_RE, '')
  let w = 0
  for (const ch of plain) {
    const cp = ch.codePointAt(0)
    if (cp !== undefined) w += codePointDisplayWidth(cp)
  }
  return w
}

const truncateDisplayWidth = (text: string, maxCols: number, suffix = ''): { value: string; truncated: boolean } => {
  if (maxCols <= 0) return { value: text + suffix, truncated: false }
  const totalW = displayWidth(text)
  const suffixW = displayWidth(suffix)
  if (totalW + suffixW <= maxCols) return { value: text + suffix, truncated: false }
  const ell = '...'
  const ellW = 3
  if (maxCols <= ellW) {
    let out = ''
    let used = 0
    for (const ch of text) {
      const rw = codePointDisplayWidth(ch.codePointAt(0) ?? 0)
      if (used + rw > maxCols) break
      out += ch
      used += rw
    }
    return { value: out, truncated: true }
  }
  let useSuffix = suffix
  let useSuffixW = suffixW
  if (ellW + useSuffixW >= maxCols) {
    useSuffix = ''
    useSuffixW = 0
  }
  const budget = maxCols - ellW - useSuffixW
  let out = ''
  let used = 0
  for (const ch of text) {
    const rw = codePointDisplayWidth(ch.codePointAt(0) ?? 0)
    if (used + rw > budget) break
    out += ch
    used += rw
  }
  return { value: out + ell + useSuffix, truncated: true }
}

export const clipBriefUrl = (rawUrl: string, maxCols: number): string => {
  const clean = collapseSingleLine(rawUrl)
  if (maxCols <= 0 || displayWidth(clean) <= maxCols) return clean
  if (maxCols < 12) return truncateDisplayWidth(clean, maxCols).value
  const ell = '...'
  const avail = maxCols - ell.length
  const headBudget = Math.floor((avail * 2) / 3)
  const tailBudget = avail - headBudget
  const chars = Array.from(clean)
  let head = ''
  let used = 0
  for (const ch of chars) {
    const rw = codePointDisplayWidth(ch.codePointAt(0) ?? 0)
    if (used + rw > headBudget) break
    head += ch
    used += rw
  }
  let tailStart = chars.length
  let tailUsed = 0
  for (let i = chars.length - 1; i >= 0; i--) {
    const rw = codePointDisplayWidth(chars[i].codePointAt(0) ?? 0)
    if (tailUsed + rw > tailBudget) break
    tailUsed += rw
    tailStart = i
  }
  return head + ell + chars.slice(tailStart).join('')
}

export const formatBriefAccessMessage = (
  status: number,
  method: string,
  path: string,
  extra: string,
  maxCols: number,
): string => {
  const prefix = status + ' | ' + collapseSingleLine(method) + ' '
  const cleanPath = collapseSingleLine(path)
  const cleanExtra = ' ' + collapseSingleLine(extra)
  const full = prefix + cleanPath + cleanExtra
  if (displayWidth(full) <= maxCols) return full
  const pathBudget = maxCols - displayWidth(prefix) - displayWidth(cleanExtra)
  if (pathBudget >= 12) return prefix + clipBriefUrl(cleanPath, pathBudget) + cleanExtra
  const rest = cleanExtra.replace(/^ \| /, '')
  const at = rest.indexOf(' | ')
  if (at < 0) return prefix + clipBriefUrl(cleanPath, maxCols - displayWidth(prefix)) + '\n  ' + cleanExtra.trim()
  const duration = rest.slice(0, at)
  const metadata = rest.slice(at + 3)
  const suffix = ' | ' + duration
  const header = prefix + clipBriefUrl(cleanPath, maxCols - displayWidth(prefix + suffix)) + suffix
  if (displayWidth(metadata) + 2 <= BRIEF_TERMINAL_COLS) return header + '\n  ' + metadata
  const traceAt = metadata.indexOf('trace=')
  if (traceAt >= 0) return header + '\n  ' + metadata.slice(0, traceAt).replace(/[ |]+$/, '') + '\n  ' + metadata.slice(traceAt)
  return header + '\n  ' + clipBriefUrl(metadata, BRIEF_TERMINAL_COLS - 2)
}

export const formatBriefBodyMessages = (request: string, response: string, lines: number, maxCols: number): string[] => {
  if (lines <= 0) return []
  const parts = [request ? '=> ' + request : '', response ? '<= ' + response : ''].filter(Boolean)
  if (parts.length === 2 && lines === 1) {
    const req = truncateDisplayWidth(request, Math.floor((maxCols - 7) / 2)).value
    const res = truncateDisplayWidth(response, maxCols - 7 - displayWidth(req)).value
    return ['=> ' + req + ' <= ' + res]
  }
  return parts.map(part => truncateDisplayWidth(part, maxCols).value)
}

const getHeaderInsensitive = (headers: HttpLogRequest['headers'], name: string): string => {
  const rec = headersToRecord(headers)
  const target = name.toLowerCase()
  for (const [k, v] of Object.entries(rec)) {
    if (k.toLowerCase() === target) return v
  }
  return ''
}

// formatBriefSingleLine 将文本/对象脱敏后格式化为简约单行预览(严格不含换行且显示列宽 <= maxCols),与 Go logger.FormatBriefSingleLine 对齐.
export const formatBriefSingleLine = (raw: unknown, maxCols: number): string => {
  if (raw === undefined || raw === null) return ''
  let rawStr = ''
  let parsedObj: unknown
  let hasParsed = false

  if (typeof raw === 'string') {
    if (!raw) return ''
    if (hasControlChars(raw)) return `<binary body ${Buffer.byteLength(raw, 'utf8')} bytes>`
    rawStr = raw
    try {
      parsedObj = JSON.parse(raw)
      hasParsed = true
    } catch {}
  } else if (Buffer.isBuffer(raw) || raw instanceof Uint8Array) {
    return `<binary body ${raw.byteLength} bytes>`
  } else if (typeof raw === 'object') {
    try {
      rawStr = JSON.stringify(raw)
      parsedObj = raw
      hasParsed = true
    } catch {
      rawStr = String(raw)
    }
  } else {
    rawStr = String(raw)
  }

  if (!rawStr) return ''
  const origBytes = Buffer.byteLength(rawStr, 'utf8')
  let text = rawStr

  if (hasParsed) {
    try {
      text = JSON.stringify(scrubSensitiveData(parsedObj))
    } catch {}
  }

  const line = collapseSingleLine(text)
  if (!line) return ''
  if (displayWidth(line) <= maxCols) return line
  return truncateDisplayWidth(line, maxCols, ` (${formatByteSize(origBytes)})`).value
}

const formatBriefResponseBody = (res: HttpLogResponse): string => {
  if (res.body === undefined || res.body === null || res.body === '') return ''
  // Fetch/Undici response.text() 会自动解压 gzip/br 但保留响应头中的 content-encoding:
  // 仅当 body 实际仍为未解压二进制(Buffer/Uint8Array 或含控制字符/U+FFFD)时才输出 <encoded body>,
  // 避免隐藏正常的 JSON 与 401/429 错误正文.
  const encoding = getHeaderInsensitive(res.headers, 'content-encoding').trim()
  if (encoding && encoding.toLowerCase() !== 'identity') {
    if (Buffer.isBuffer(res.body) || res.body instanceof Uint8Array) {
      return truncateDisplayWidth(`<encoded body ${res.body.byteLength} bytes; content-encoding=${encoding}>`, BRIEF_OUTBOUND_BODY_MAX_COLS).value
    }
    if (typeof res.body === 'string' && (hasControlChars(res.body) || res.body.includes('\uFFFD'))) {
      return truncateDisplayWidth(`<encoded body ${Buffer.byteLength(res.body, 'utf8')} bytes; content-encoding=${encoding}>`, BRIEF_OUTBOUND_BODY_MAX_COLS).value
    }
  }
  const ct = getHeaderInsensitive(res.headers, 'content-type')
  if (ct && isBinaryContentType(ct)) {
    if (typeof res.body === 'string' && res.body.startsWith('<binary ') && res.body.endsWith('>')) {
      return truncateDisplayWidth(collapseSingleLine(res.body), BRIEF_OUTBOUND_BODY_MAX_COLS).value
    }
    const size = typeof res.body === 'string' ? Buffer.byteLength(res.body, 'utf8') : 0
    return truncateDisplayWidth(`<binary ${ct} ${size} bytes>`, BRIEF_OUTBOUND_BODY_MAX_COLS).value
  }
  return formatBriefSingleLine(res.body, BRIEF_OUTBOUND_BODY_MAX_COLS)
}

const formatBody = (body: string | object | undefined): string => {
  if (body === undefined || body === null) return ''
  if (typeof body === 'object') {
    try { return JSON.stringify(scrubSensitiveData(body), null, 2) } catch { return String(body) }
  }
  const s = String(body)
  if (hasControlChars(s)) return `<binary body ${Buffer.byteLength(s, 'utf8')} bytes>`
  try {
    const parsed = JSON.parse(s)
    return JSON.stringify(scrubSensitiveData(parsed), null, 2)
  } catch {
    return s
  }
}

const truncateBody = (formatted: string): string => {
  if (env.isDev) return formatted
  if (formatted.length <= 200) return formatted
  return formatted.slice(0, 200) + '...'
}

// ========== 颜色工具 ==========

const colorMethod = (method: string): string => {
  switch (method) {
    case 'GET': case 'HEAD': return kleur.green(method)
    case 'POST': return kleur.yellow(method)
    case 'PUT': return kleur.cyan(method)
    case 'DELETE': return kleur.red(method)
    case 'PATCH': return kleur.magenta(method)
    case 'OPTIONS': return kleur.gray(method)
    default: return kleur.white(method)
  }
}

const colorStatus = (status: number): string => {
  if (status >= 500) return kleur.red(String(status))
  if (status >= 400) return kleur.yellow(String(status))
  if (status >= 300) return kleur.cyan(String(status))
  return kleur.green(String(status))
}

const colorDuration = (ms: number): string => {
  if (ms > 1000) return kleur.red(`${ms}ms`)
  if (ms > 200) return kleur.yellow(`${ms}ms`)
  return kleur.green(`${ms}ms`)
}

const colorHeader = (key: string, value: string): string => `${kleur.cyan(key)}: ${value}`

const dim = (s: string): string => kleur.gray(s)

const colorUrl = (url: string): string => {
  let u: URL | null = null
  try {
    u = new URL(url)
  } catch {}
  if (!u) return kleur.blue(url)
  const search = u.search ? dim(u.search) : ''
  return `${dim(u.protocol + '//')}${kleur.bold().blue(u.host)}${kleur.white(u.pathname)}${search}`
}

// ========== 格式化函数 ==========

const formatHttpie = (label: string, req: HttpLogRequest, res: HttpLogResponse): string => {
  const lines: string[] = []
  const separator = dim('─'.repeat(40))
  lines.push(`${kleur.bold().cyan(`[${label}]`)} ${separator}`)

  let urlObj: URL | null = null
  try { urlObj = new URL(req.url) } catch {}
  const path = urlObj ? `${urlObj.pathname}${urlObj.search}` : req.url
  const host = urlObj?.host || ''
  lines.push(`${colorMethod(req.method)} ${path} ${dim('HTTP/1.1')}`)
  if (host) lines.push(colorHeader('Host', host))

  const reqHeaders = scrubHeaders(headersToRecord(req.headers))
  for (const [k, v] of Object.entries(reqHeaders)) {
    if (k.toLowerCase() === 'host') continue
    lines.push(colorHeader(k, v))
  }

  const reqBody = formatBody(req.body)
  if (reqBody) {
    lines.push('')
    lines.push(truncateBody(reqBody))
  }

  lines.push('')

  const statusText = getStatusText(res.status)
  const duration = res.durationMs !== undefined ? ` (${colorDuration(res.durationMs)})` : ''
  lines.push(`${dim('HTTP/1.1')} ${colorStatus(res.status)} ${statusText}${duration}`)

  const resHeaders = scrubHeaders(headersToRecord(res.headers))
  for (const [k, v] of Object.entries(resHeaders)) {
    lines.push(colorHeader(k, v))
  }

  const resBody = formatBody(res.body)
  if (resBody) {
    lines.push('')
    lines.push(truncateBody(resBody))
  }

  return lines.join('\n')
}

const formatBordered = (label: string, req: HttpLogRequest, res: HttpLogResponse): string => {
  const lines: string[] = []
  const bar = dim('─'.repeat(40))
  lines.push(`${kleur.bold().cyan(`[${label}]`)} ${dim('┌─')} ${kleur.bold().white('REQUEST')} ${bar}`)
  lines.push(`${dim('│')} ${colorMethod(req.method)} ${req.url}`)

  const reqHeaders = scrubHeaders(headersToRecord(req.headers))
  for (const [k, v] of Object.entries(reqHeaders)) {
    lines.push(`${dim('│')} ${colorHeader(k, v)}`)
  }

  const reqBody = formatBody(req.body)
  if (reqBody) {
    for (const line of truncateBody(reqBody).split('\n')) {
      lines.push(`${dim('│')} ${line}`)
    }
  }

  const duration = res.durationMs !== undefined ? ` (${colorDuration(res.durationMs)})` : ''
  lines.push(`${dim('├─')} ${kleur.bold().white('RESPONSE')} ${colorStatus(res.status)}${duration} ${bar}`)

  const resHeaders = scrubHeaders(headersToRecord(res.headers))
  for (const [k, v] of Object.entries(resHeaders)) {
    lines.push(`${dim('│')} ${colorHeader(k, v)}`)
  }

  const resBody = formatBody(res.body)
  if (resBody) {
    for (const line of truncateBody(resBody).split('\n')) {
      lines.push(`${dim('│')} ${line}`)
    }
  }

  lines.push(`${dim('└')}${bar}`)
  return lines.join('\n')
}

const getStatusText = (status: number): string => {
  const map: Record<number, string> = {
    200: 'OK', 201: 'Created', 204: 'No Content',
    301: 'Moved Permanently', 302: 'Found', 304: 'Not Modified',
    400: 'Bad Request', 401: 'Unauthorized', 403: 'Forbidden', 404: 'Not Found',
    408: 'Request Timeout', 423: 'Locked', 429: 'Too Many Requests',
    500: 'Internal Server Error', 502: 'Bad Gateway', 503: 'Service Unavailable', 504: 'Gateway Timeout',
  }
  return map[status] || ''
}

// ========== 核心导出 ==========

const formatCompact = (label: string, req: HttpLogRequest, res: HttpLogResponse): string =>
  formatBrief(label, { method: req.method, url: req.url }, { status: res.status, durationMs: res.durationMs })

// formatBrief 简约模式出站 HTTP 格式: 严格 1~3 条 120 列终端显示行(首行计入 NestJS logger 前缀预算, 第 2/3 行独立起行),与 Go formatBrief 对齐
const formatBrief = (label: string, req: HttpLogRequest, res: HttpLogResponse): string => {
  const lines: string[] = []
  const cleanLabel = collapseSingleLine(label)
  const plainDuration = res.durationMs !== undefined ? ` (${res.durationMs}ms)` : ''
  const duration = res.durationMs !== undefined ? ` (${colorDuration(res.durationMs)})` : ''
  let cleanUrl = collapseSingleLine(req.url)
  const fixedPlain = `[${cleanLabel}] ${req.method}  -> ${res.status}${plainDuration}`
  const urlBudget = briefHttpHeaderCols() - displayWidth(fixedPlain)
  if (urlBudget >= 12) {
    cleanUrl = clipBriefUrl(cleanUrl, urlBudget)
  }
  let header = `${kleur.bold().cyan(`[${cleanLabel}]`)} ${colorMethod(req.method)} ${colorUrl(cleanUrl)} ${dim('->')} ${colorStatus(res.status)}${duration}`
  if (displayWidth(header) > briefHttpHeaderCols()) {
    const plainHeader = `[${cleanLabel}] ${req.method} ${cleanUrl} -> ${res.status}${plainDuration}`
    header = truncateDisplayWidth(plainHeader, briefHttpHeaderCols()).value
  }
  lines.push(header)
  const reqLine = formatBriefSingleLine(req.body, BRIEF_OUTBOUND_BODY_MAX_COLS)
  if (reqLine) lines.push(`  ${dim('=>')} ${reqLine}`)
  const resLine = formatBriefResponseBody(res)
  if (resLine) {
    const arrow = res.status === 0 || res.status >= 400 ? kleur.yellow('<=') : dim('<=')
    lines.push(`  ${arrow} ${resLine}`)
  }
  return lines.join('\n')
}

export const logHttpExchange = (
  req: HttpLogRequest, res: HttpLogResponse, label = 'HTTP', options: { compact?: boolean } = {},
): void => {
  const style = getActiveStyle()
  if (!style) return
  const formatted = options.compact
    ? formatCompact(label, req, res)
    : style === 'compact'
      ? formatBrief(label, req, res)
      : style === 'httpie'
        ? formatHttpie(label, req, res)
        : formatBordered(label, req, res)
  httpLog.debug(formatted)
}

export const loggedFetch = async (
  url: string | URL, init?: RequestInit & { dispatcher?: any }, options?: { label?: string; compact?: boolean },
): Promise<Response> => {
  const style = getActiveStyle()
  if (!style) return fetch(url, init)

  const start = Date.now()
  const response = await fetch(url, init)
  const durationMs = Date.now() - start

  let reqBody: string | object | undefined
  let bodyText: string | undefined
  if (options?.compact) {
    // compact 模式不读取响应 body，避免 clone+read 开销
  } else {
    const ct = response.headers.get('content-type') || ''
    if (ct && isBinaryContentType(ct)) {
      const size = Number(response.headers.get('content-length') || 0)
      bodyText = `<binary ${ct} ${Number.isFinite(size) && size > 0 ? size : 0} bytes>`
    } else {
      const cloned = response.clone()
      bodyText = await cloned.text().catch(() => '<read-failed>')
    }
    if (init?.body) {
      if (typeof init.body === 'string') reqBody = init.body
      else if (init.body instanceof URLSearchParams) reqBody = init.body.toString()
      else if (typeof init.body === 'object') reqBody = String(init.body)
    }
  }
  logHttpExchange(
    { method: init?.method || 'GET', url: String(url), headers: init?.headers, body: reqBody },
    { status: response.status, headers: options?.compact ? undefined : response.headers, body: bodyText, durationMs },
    options?.label || 'HTTP',
    { compact: options?.compact },
  )

  return response
}

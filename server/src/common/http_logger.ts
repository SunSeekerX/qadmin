import { Logger } from '@nestjs/common'
import * as kleur from 'kleur'

import { env } from 'src/common/env'
import { scrubSensitiveData } from 'src/common/log_scrub'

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

// ========== 风格解析 ==========

type LogStyle = 'httpie' | 'bordered'

const getActiveStyle = (): LogStyle | null => {
  const style = env.httpLogStyle
  if (style === 'off') return null
  if (style === 'httpie' || style === 'bordered') return style
  return env.isDev ? 'httpie' : null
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

const formatBody = (body: string | object | undefined): string => {
  if (body === undefined || body === null) return ''
  if (typeof body === 'object') {
    try { return JSON.stringify(scrubSensitiveData(body), null, 2) } catch { return String(body) }
  }
  const s = String(body)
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

const formatCompact = (label: string, req: HttpLogRequest, res: HttpLogResponse): string => {
  const duration = res.durationMs !== undefined ? ` (${colorDuration(res.durationMs)})` : ''
  return `${kleur.bold().cyan(`[${label}]`)} ${colorMethod(req.method)} ${req.url} ${colorStatus(res.status)}${duration}`
}

export const logHttpExchange = (
  req: HttpLogRequest, res: HttpLogResponse, label = 'HTTP', options: { compact?: boolean } = {},
): void => {
  const style = getActiveStyle()
  if (!style) return
  const formatted = options.compact
    ? formatCompact(label, req, res)
    : style === 'httpie' ? formatHttpie(label, req, res) : formatBordered(label, req, res)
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
    const cloned = response.clone()
    bodyText = await cloned.text().catch(() => '<read-failed>')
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

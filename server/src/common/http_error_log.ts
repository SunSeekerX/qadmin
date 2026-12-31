import { HttpException, Logger } from '@nestjs/common'
import { performance } from 'node:perf_hooks'
import type { Request, Response } from 'express'

import { env } from './env'
import { resolveAccessLogLevel } from './access_log_level'
import { BRIEF_TERMINAL_COLS, briefInterceptorAccessCols, formatBriefAccessMessage, formatBriefSingleLine } from './http_logger'

const requestStarts = new WeakMap<Request, number>()
const errorLog = new Logger('LogInterceptor')

export const startHttpRequestLog = (request: Request, start: number): void => { requestStarts.set(request, start) }

// 简约异常仅由全局过滤器输出;操作审计与拦截器保留统计,不重复打印堆栈。
export const logCompactHttpError = (request: Request, response: Response, error: unknown, status: number): void => {
  const start = requestStarts.get(request)
  const duration = start === undefined ? '?' : (performance.now() - start).toFixed(1)
  const trace = response.locals?._traceId ?? response.getHeader('X-Request-Id')
  const extra = ` | ${duration}ms | ${request.ip ?? ''}${trace ? ' | trace=' + trace : ''}`
  let message = formatBriefAccessMessage(status, request.method, request.originalUrl || request.url, extra, briefInterceptorAccessCols())
  if (message.split('\n').length < 3 && (env.logLevel === 'debug' || !(error instanceof HttpException))) {
    const firstFrame = error instanceof Error ? error.stack?.split('\n').slice(1).map(line => line.trim()).find(Boolean) : undefined
    const detail = error instanceof HttpException ? error.getResponse() : error instanceof Error ? { message: error.message, at: firstFrame } : String(error)
    const body = formatBriefSingleLine(detail, BRIEF_TERMINAL_COLS - 5)
    if (body) message += '\n  <= ' + body
  }
  errorLog[resolveAccessLogLevel(status, response.locals?._localReject === true)](message)
}

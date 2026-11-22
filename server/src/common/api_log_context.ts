import type { Request } from 'express'

export interface ApiErrorRecord {
  timestamp: number
  method: string
  path: string
  route?: string
  statusCode: number
  businessCode?: number
  duration: number
  ip?: string
  userAgent?: string
  traceId?: string
  clientRequestId?: string
  errorType?: string
  message?: string
  stack?: string
}

let sink: { recordApiError(record: ApiErrorRecord): void } | null = null
export const setApiErrorSink = (value: typeof sink): void => { sink = value }
export const recordApiError = (record: ApiErrorRecord): void => { sink?.recordApiError(record) }
export const getReqIP = (request: Request): string => request.ip ?? request.socket?.remoteAddress ?? ''

import type { Request } from 'express'

// 审计日志端口令牌：切断 common/（guards / interceptors）对 modules/monitor/mon_log.service 的反向依赖
export const AUDIT_LOG_SINK = Symbol('AUDIT_LOG_SINK')

export interface OperLogRecord {
  title: string
  businessType: string
  method: string
  requestMethod: string
  operName?: string
  deptName?: string
  operUrl?: string
  operIp?: string
  operLocation?: string
  operParam?: string
  jsonResult?: string
  status?: number
  errorMsg?: string
  operTime?: string
}

export interface AuditLogSink {
  addOperLog(operLog: OperLogRecord): Promise<unknown>
  addLogininfor(request: Request, msg: string, token?: string, sessionId?: string, jwtToken?: string): Promise<unknown>
}

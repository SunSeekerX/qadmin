import { randomBytes } from 'crypto'
import { Request, Response, NextFunction } from 'express'

// 请求诊断 trace：入口生成短 id，写响应头 X-Request-Id + res.locals._traceId，
// access 行与业务日志一律拼 logTrace(res)，报障后按号把一次请求的全部日志行捞回来。
//
// 落地形态与 llysc 一致（同样的 " trace=xxx" 日志片段、同样的 res.locals._traceId 载体），
// 差别只在头名：llysc 用 X-Relay-Trace-Id（那是 AI 中继的转发链契约），本仓是管理后台，
// 用通用的 X-Request-Id。Go 端 middleware/request_trace.go 与本文件逐语义一致，改一端必同步。

// TRACE_HEADER 响应头名。收口成常量而非各处写字面量：写入方在中间件、读取方在 access 行与前端报障提示，
// 任一处拼写漂移都不报错，只是那条链从此查不到（llysc pkg/tracehdr 同款理由）
export const TRACE_HEADER = 'X-Request-Id'

// nextTraceId 随机短 id：多 worker（PM2 cluster）与跨端（Go/NestJS 同时在跑）都不撞号，
// 故用随机而非自增计数器。前缀 n 标记 NestJS 产出，便于一眼看出这条请求由哪个后端处理
export const nextTraceId = (): string => 'n' + randomBytes(5).toString('hex')

// logTrace 取本次请求的 trace id 拼成日志片段（无 trace 时返回空串，不产出裸 "trace="）。
//
// 单一实现收口：热路径的 warn/error 一律 spread 本函数，禁止各处内联 `res.locals?._traceId`。
// 理由与 llysc 同：调用点会长到几百个，内联长链不但啰嗦，更会在有人误用别的「请求级」字段
// （并发槽 id、日志行 id 之类会被重试链改写的值）时无处收口。
export const logTrace = (res: { locals?: Record<string, any> } | undefined | null): string => {
  const traceId = res?.locals?._traceId
  return traceId ? ` trace=${traceId}` : ''
}

// requestTraceMiddleware 全局中间件：必须在路由匹配之前挂（app.use 而非拦截器）——
// 拦截器只在匹配到 handler 后才跑，404 与守卫拒绝的请求就拿不到号，而那两类恰是报障高发区。
// 客户端已带 X-Request-Id 时沿用它（网关/前端可能已生成），否则本地生成。
export const requestTraceMiddleware = (req: Request, res: Response, next: NextFunction): void => {
  const inbound = req.headers[TRACE_HEADER.toLowerCase()]
  // 客户端传入值只接受 URL 安全短串：它会被原样打进日志与响应头，放任长度/字符会让日志被注入换行
  const reuse = typeof inbound === 'string' && inbound.length <= 64 && /^[A-Za-z0-9_-]+$/.test(inbound)
  const traceId = reuse ? inbound : nextTraceId()
  res.locals._traceId = traceId
  res.setHeader(TRACE_HEADER, traceId)
  next()
}

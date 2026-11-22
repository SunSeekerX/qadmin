import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, dataObj, unauthorized } from '@/lib/schemas'

const logPage = () => paged().extend({ data: z.object({ rows: z.array(z.object({ timestamp: z.number(), event_id: z.string() }).passthrough()), total: z.number(), nextCursor: z.string(), endTime: z.string() }).passthrough() })
export default defineContract({
  module: 'monitor.api_observability',
  endpoints: [
    { id: 'access_logs', method: 'GET', path: '/monitor/api-access/logs', description: '访问日志游标分页', auth: 'admin', request: { query: { hours: 24, pageSize: 10 } }, response: { status: 200, schema: logPage() } },
    { id: 'error_logs', method: 'GET', path: '/monitor/errors/logs', description: '错误日志游标分页', auth: 'admin', request: { query: { hours: 24, limit: 10 } }, response: { status: 200, schema: logPage() } },
    { id: 'go_access_logs', method: 'GET', path: '/monitor/api-access/logs', description: 'Go运行时访问日志', auth: 'admin', request: { query: { runtime: 'go', pageSize: 10 } }, response: { status: 200, schema: logPage() } },
    { id: 'config', method: 'GET', path: '/monitor/api-access/config', description: '共享慢请求设置', auth: 'admin', response: { status: 200, schema: dataObj(z.object({ enabled: z.boolean(), thresholdMs: z.number(), ignoreStreams: z.boolean(), exemptions: z.array(z.object({ method: z.string(), path: z.string() })) })) } },
    { id: 'access_no_token', method: 'GET', path: '/monitor/api-access/logs', description: '日志查询需要认证', auth: 'admin', expect: 'unauthorized', response: { status: 200, schema: unauthorized() } },
    { id: 'error_no_token', method: 'GET', path: '/monitor/errors/logs', description: '错误查询需要认证', auth: 'admin', expect: 'unauthorized', response: { status: 200, schema: unauthorized() } },
  ],
})

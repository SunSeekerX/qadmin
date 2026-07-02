import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, unauthorized } from '@/lib/schemas'

// API 日志：只读查询 + 清空(破坏性，见 lifecycle 不做；这里仅查询 + 负向)
export default defineContract({
  module: 'infra.api_log',
  endpoints: [
    {
      id: 'access_list',
      method: 'GET',
      path: '/infra/api-log/access/list',
      description: '分页查询访问日志',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged() },
    },
    {
      id: 'error_list',
      method: 'GET',
      path: '/infra/api-log/error/list',
      description: '分页查询错误日志',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged() },
    },
    {
      id: 'access_list_no_token',
      method: 'GET',
      path: '/infra/api-log/access/list',
      description: '无 token 查询访问日志应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: unauthorized() },
    },
  ],
})

import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, dataObj, unauthorized, validationError } from '@/lib/schemas'

export default defineContract({
  module: 'biz.isay',
  endpoints: [
    {
      id: 'public_list',
      method: 'GET',
      path: '/isay/public',
      description: '公开随言分页',
      auth: 'none',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: dataObj(z.object({ rows: z.array(z.any()), total: z.number() }).passthrough()) },
    },
    {
      id: 'list',
      method: 'GET',
      path: '/isay/list',
      description: '后台随言分页',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged(z.object({ id: z.number(), content: z.string() }).passthrough()) },
    },
    {
      id: 'detail',
      method: 'GET',
      path: '/isay/:id',
      description: '随言详情',
      auth: 'admin',
      response: { status: 200, schema: dataObj(z.object({ id: z.number(), content: z.string() }).passthrough()) },
    },
    {
      id: 'list_no_token',
      method: 'GET',
      path: '/isay/list',
      description: '无 token 查询随言应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'add_validation',
      method: 'POST',
      path: '/isay',
      description: '新增随言缺必填应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { status: '0' } },
      response: { status: 400, schema: validationError() },
    },
  ],
})

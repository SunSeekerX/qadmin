import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, unauthorized, validationError } from '@/lib/schemas'

export default defineContract({
  module: 'system.sensitive_word',
  endpoints: [
    {
      id: 'list',
      method: 'GET',
      path: '/system/sensitive-word/list',
      description: '分页查询敏感词',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged(z.object({ id: z.number(), word: z.string() }).passthrough()) },
    },
    {
      id: 'test_text',
      method: 'POST',
      path: '/system/sensitive-word/test',
      description: '检测文本是否含敏感词',
      auth: 'admin',
      request: { body: { text: '正常文本无敏感词' } },
      response: { status: 200, schema: z.object({ code: z.literal(200), data: z.object({ valid: z.boolean() }).passthrough() }).passthrough() },
    },
    {
      id: 'list_no_token',
      method: 'GET',
      path: '/system/sensitive-word/list',
      description: '无 token 查询敏感词应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'add_validation',
      method: 'POST',
      path: '/system/sensitive-word',
      description: '新增敏感词缺 word 应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { status: '0' } },
      response: { status: 400, schema: validationError() },
    },
  ],
})

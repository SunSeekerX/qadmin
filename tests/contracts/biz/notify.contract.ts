import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { dataObj, paged, unauthorized, validationError } from '@/lib/schemas'

export default defineContract({
  module: 'system.notify',
  endpoints: [
    {
      id: 'template_list',
      method: 'GET',
      path: '/system/notify/template/list',
      description: '分页查询站内信模板',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged(z.object({ id: z.number(), code: z.string() }).passthrough()) },
    },
    {
      id: 'my_message_list',
      method: 'GET',
      path: '/system/notify/message/my-list',
      description: '我的站内信分页',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged() },
    },
    {
      id: 'unread_count',
      method: 'GET',
      path: '/system/notify/message/unread-count',
      description: '我的站内信未读数',
      auth: 'admin',
      response: { status: 200, schema: dataObj(z.number()) },
    },
    {
      id: 'template_list_no_token',
      method: 'GET',
      path: '/system/notify/template/list',
      description: '无 token 查询模板应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'add_template_validation',
      method: 'POST',
      path: '/system/notify/template',
      description: '新增模板缺必填应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 123 } },
      response: { status: 400, schema: validationError() },
    },
  ],
})

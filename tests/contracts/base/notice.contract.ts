import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, dataObj, unauthorized, validationError } from '@/lib/schemas'

export default defineContract({
  module: 'base.notice',
  endpoints: [
    {
      id: 'list_notices',
      method: 'GET',
      path: '/system/notice/list',
      description: '分页查询通知公告',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged(z.object({ noticeId: z.number() }).passthrough()) },
    },
    {
      id: 'get_notice_by_id',
      method: 'GET',
      path: '/system/notice/:noticeId',
      description: '按 ID 获取通知',
      auth: 'admin',
      response: { status: 200, schema: dataObj() },
    },
    {
      id: 'list_notices_no_token',
      method: 'GET',
      path: '/system/notice/list',
      description: '无 token 查询通知应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'add_notice_validation',
      method: 'POST',
      path: '/system/notice',
      description: '新增通知缺必填应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { noticeTitle: 123 } },
      response: { status: 400, schema: validationError() },
    },
  ],
})

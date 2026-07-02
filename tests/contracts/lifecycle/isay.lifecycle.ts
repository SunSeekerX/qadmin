import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, paged, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

const CONTENT = `${TEST_PREFIX}isay_content`
const rowSchema = z.object({ id: z.number(), content: z.string() }).passthrough()

export default defineLifecycle({
  module: 'biz.isay',
  steps: [
    {
      id: 'create',
      description: '新增随言',
      method: 'POST',
      path: '/isay',
      body: { content: CONTENT, status: '0' },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按关键词反查随言 id',
      method: 'GET',
      path: '/isay/list',
      query: { pageNum: 1, pageSize: 10, keyword: CONTENT },
      response: { schema: paged(rowSchema) },
      after: (data, ctx) => {
        const row = (data.rows as Array<{ id: number; content: string }>).find((item) => item.content === CONTENT)
        if (!row) throw new Error(`反查不到新增随言 ${CONTENT}`)
        ctx.vars.id = row.id
      },
    },
    {
      id: 'get',
      description: '按 id 获取随言详情',
      method: 'GET',
      path: (ctx) => `/isay/${ctx.vars.id}`,
      response: { schema: dataObj(rowSchema) },
    },
    {
      id: 'update',
      description: '修改随言内容',
      method: 'PUT',
      path: '/isay',
      body: (ctx) => ({ id: ctx.vars.id, content: `${CONTENT}_updated`, status: '1' }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除随言',
      method: 'DELETE',
      path: (ctx) => `/isay/${ctx.vars.id}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认随言已删除',
      method: 'GET',
      path: '/isay/list',
      query: { pageNum: 1, pageSize: 10, keyword: CONTENT },
      response: { schema: paged(rowSchema) },
      after: (data) => {
        if ((data.rows as Array<{ content: string }>).some((item) => item.content.includes(CONTENT))) {
          throw new Error(`删除后仍查到随言 ${CONTENT}`)
        }
      },
    },
  ],
  cleanup: async (ctx) => {
    if (ctx.vars.id) await ctx.del(`/isay/${ctx.vars.id}`).catch(() => {})
  },
})

import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 站内信模板 CRUD 闭环：按 code(qa_test_) 反查 id
const CODE = `${TEST_PREFIX}tpl`
const row = z.object({ id: z.number(), code: z.string() }).passthrough()
const pagedRow = z.object({ code: z.literal(200), data: z.object({ rows: z.array(row), total: z.number() }).passthrough() }).passthrough()

export default defineLifecycle({
  module: 'system.notify',
  steps: [
    {
      id: 'create',
      description: '新增站内信模板',
      method: 'POST',
      path: '/system/notify/template',
      body: { name: 'QA模板', code: CODE, content: '你好 {name}', type: 'system', status: '0' },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按 code 反查模板 id',
      method: 'GET',
      path: '/system/notify/template/list',
      query: { pageNum: 1, pageSize: 10, code: CODE },
      response: { schema: pagedRow },
      after: (data, ctx) => {
        const r = (data.rows as any[]).find((x) => x.code === CODE)
        if (!r) throw new Error(`反查不到模板 ${CODE}`)
        ctx.vars.id = r.id
      },
    },
    {
      id: 'get',
      description: '模板详情',
      method: 'GET',
      path: (ctx) => `/system/notify/template/${ctx.vars.id}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '编辑模板内容',
      method: 'PUT',
      path: '/system/notify/template',
      body: (ctx) => ({ id: ctx.vars.id, name: 'QA模板-改', code: CODE, content: '您好 {name}', type: 'system', status: '0' }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除模板',
      method: 'DELETE',
      path: (ctx) => `/system/notify/template/${ctx.vars.id}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认模板已删除',
      method: 'GET',
      path: '/system/notify/template/list',
      query: { pageNum: 1, pageSize: 10, code: CODE },
      response: { schema: pagedRow },
      after: (data) => {
        if ((data.rows as any[]).some((x) => x.code === CODE)) throw new Error(`删除后仍查到 ${CODE}`)
      },
    },
  ],
})

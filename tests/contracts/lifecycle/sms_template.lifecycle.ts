import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

const CODE = `${TEST_PREFIX}sms_tpl`
const row = z.object({ id: z.number(), code: z.string() }).passthrough()
const pagedRow = z.object({ code: z.literal(200), data: z.object({ rows: z.array(row), total: z.number() }).passthrough() }).passthrough()

export default defineLifecycle({
  module: 'system.sms_template',
  steps: [
    {
      id: 'create',
      description: '新增短信模板',
      method: 'POST',
      path: '/system/sms/template',
      body: { code: CODE, name: 'QA短信模板', content: 'sms {name}', apiTemplateId: 'TMP001', channelId: 1, status: '0' },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按 code 反查短信模板 id',
      method: 'GET',
      path: '/system/sms/template/list',
      query: { pageNum: 1, pageSize: 10, code: CODE },
      response: { schema: pagedRow },
      after: (data, ctx) => {
        const row = (data.rows as Array<{ id: number; code: string }>).find((item) => item.code === CODE)
        if (!row) throw new Error(`反查不到短信模板 ${CODE}`)
        ctx.vars.id = row.id
      },
    },
    {
      id: 'get',
      description: '读取短信模板详情',
      method: 'GET',
      path: (ctx) => `/system/sms/template/${ctx.vars.id}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '修改短信模板内容',
      method: 'PUT',
      path: '/system/sms/template',
      body: (ctx) => ({ id: ctx.vars.id, code: CODE, name: 'QA短信模板-改', content: 'sms updated', apiTemplateId: 'TMP002', channelId: 1, status: '1' }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除短信模板',
      method: 'DELETE',
      path: (ctx) => `/system/sms/template/${ctx.vars.id}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认短信模板已删除',
      method: 'GET',
      path: '/system/sms/template/list',
      query: { pageNum: 1, pageSize: 10, code: CODE },
      response: { schema: pagedRow },
      after: (data) => {
        if ((data.rows as Array<{ code: string }>).some((item) => item.code === CODE)) throw new Error(`删除后仍查到短信模板 ${CODE}`)
      },
    },
  ],
})

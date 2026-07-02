import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 短信渠道 CRUD 闭环（纯 DB 配置，不触发短信发送）
// 按 signature(qa_test_sig) 反查 id；用 debug 渠道编码不依赖真实网关
const SIG = `${TEST_PREFIX}sig`
const row = z.object({ id: z.number(), signature: z.string() }).passthrough()
const pagedRow = z.object({ code: z.literal(200), data: z.object({ rows: z.array(row), total: z.number() }).passthrough() }).passthrough()

export default defineLifecycle({
  module: 'system.sms_channel',
  steps: [
    {
      id: 'create',
      description: '新增短信渠道',
      method: 'POST',
      path: '/system/sms/channel',
      body: { signature: SIG, code: 'debug', status: '0' },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按 signature 反查 id',
      method: 'GET',
      path: '/system/sms/channel/list',
      query: { pageNum: 1, pageSize: 10, signature: SIG },
      response: { schema: pagedRow },
      after: (data, ctx) => {
        const r = (data.rows as any[]).find((x) => x.signature === SIG)
        if (!r) throw new Error(`反查不到短信渠道 ${SIG}`)
        ctx.vars.id = r.id
      },
    },
    {
      id: 'get',
      description: '短信渠道详情',
      method: 'GET',
      path: (ctx) => `/system/sms/channel/${ctx.vars.id}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '修改短信渠道签名',
      method: 'PUT',
      path: '/system/sms/channel',
      body: (ctx) => ({ id: ctx.vars.id, signature: `${SIG}-改`, code: 'debug', status: '1' }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除短信渠道',
      method: 'DELETE',
      path: (ctx) => `/system/sms/channel/${ctx.vars.id}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认短信渠道已删除',
      method: 'GET',
      path: '/system/sms/channel/list',
      query: { pageNum: 1, pageSize: 10, signature: `${SIG}-改` },
      response: { schema: pagedRow },
      after: (data) => {
        if ((data.rows as any[]).some((x) => String(x.signature).startsWith(SIG))) throw new Error(`删除后仍查到 ${SIG}`)
      },
    },
  ],
})

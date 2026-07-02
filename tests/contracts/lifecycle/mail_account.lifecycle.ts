import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 邮箱账号 CRUD 闭环（纯 DB 配置，不触发 SMTP 发送）
// 按 mail(qa_test_@example.com) 反查 id
const MAIL = `${TEST_PREFIX}mail@example.com`
const row = z.object({ id: z.number(), mail: z.string() }).passthrough()
const pagedRow = z.object({ code: z.literal(200), data: z.object({ rows: z.array(row), total: z.number() }).passthrough() }).passthrough()

export default defineLifecycle({
  module: 'system.mail_account',
  steps: [
    {
      id: 'create',
      description: '新增邮箱账号',
      method: 'POST',
      path: '/system/mail/account',
      body: { name: 'QA账号', mail: MAIL, host: 'smtp.example.com', port: 465, ssl: '1', status: '0' },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按 mail 反查 id',
      method: 'GET',
      path: '/system/mail/account/list',
      query: { pageNum: 1, pageSize: 10, mail: MAIL },
      response: { schema: pagedRow },
      after: (data, ctx) => {
        const r = (data.rows as any[]).find((x) => x.mail === MAIL)
        if (!r) throw new Error(`反查不到邮箱账号 ${MAIL}`)
        ctx.vars.id = r.id
      },
    },
    {
      id: 'get',
      description: '邮箱账号详情',
      method: 'GET',
      path: (ctx) => `/system/mail/account/${ctx.vars.id}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '修改邮箱账号别名',
      method: 'PUT',
      path: '/system/mail/account',
      body: (ctx) => ({ id: ctx.vars.id, name: 'QA账号-改', mail: MAIL, host: 'smtp.example.com', port: 587, ssl: '0', status: '1' }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除邮箱账号',
      method: 'DELETE',
      path: (ctx) => `/system/mail/account/${ctx.vars.id}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认邮箱账号已删除',
      method: 'GET',
      path: '/system/mail/account/list',
      query: { pageNum: 1, pageSize: 10, mail: MAIL },
      response: { schema: pagedRow },
      after: (data) => {
        if ((data.rows as any[]).some((x) => x.mail === MAIL)) throw new Error(`删除后仍查到 ${MAIL}`)
      },
    },
  ],
})

import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 敏感词 CRUD 闭环：create 不回 id，按 word(qa_test_) 反查
const WORD = `${TEST_PREFIX}word`
const row = z.object({ id: z.number(), word: z.string() }).passthrough()
const pagedRow = z.object({ code: z.literal(200), data: z.object({ rows: z.array(row), total: z.number() }).passthrough() }).passthrough()

export default defineLifecycle({
  module: 'system.sensitive_word',
  steps: [
    {
      id: 'create',
      description: '新增敏感词',
      method: 'POST',
      path: '/system/sensitive-word',
      body: { word: WORD, status: '0' },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按 word 反查 id',
      method: 'GET',
      path: '/system/sensitive-word/list',
      query: { pageNum: 1, pageSize: 10, word: WORD },
      response: { schema: pagedRow },
      after: (data, ctx) => {
        const r = (data.rows as any[]).find((x) => x.word === WORD)
        if (!r) throw new Error(`反查不到敏感词 ${WORD}`)
        ctx.vars.id = r.id
      },
    },
    {
      id: 'get',
      description: '敏感词详情',
      method: 'GET',
      path: (ctx) => `/system/sensitive-word/${ctx.vars.id}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '编辑敏感词状态',
      method: 'PUT',
      path: '/system/sensitive-word',
      body: (ctx) => ({ id: ctx.vars.id, word: WORD, status: '1' }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除敏感词',
      method: 'DELETE',
      path: (ctx) => `/system/sensitive-word/${ctx.vars.id}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认敏感词已删除',
      method: 'GET',
      path: '/system/sensitive-word/list',
      query: { pageNum: 1, pageSize: 10, word: WORD },
      response: { schema: pagedRow },
      after: (data) => {
        if ((data.rows as any[]).some((x) => x.word === WORD)) throw new Error(`删除后仍查到 ${WORD}`)
      },
    },
  ],
})

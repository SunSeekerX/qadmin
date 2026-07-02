import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, paged, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 通知公告 CRUD 闭环：无唯一键，按标题反查 id
const TITLE = `${TEST_PREFIX}notice`
const noticeRow = z.object({ noticeId: z.number(), noticeTitle: z.string() }).passthrough()

export default defineLifecycle({
  module: 'base.notice',
  steps: [
    {
      id: 'create',
      description: '新增通知',
      method: 'POST',
      path: '/system/notice',
      body: { noticeTitle: TITLE, noticeType: '1', status: '0', noticeContent: 'QA测试内容' },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按标题反查通知 id',
      method: 'GET',
      path: '/system/notice/list',
      query: { pageNum: 1, pageSize: 10, noticeTitle: TITLE },
      response: { schema: paged(noticeRow) },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((r) => r.noticeTitle === TITLE)
        if (!row) throw new Error(`反查不到通知 ${TITLE}`)
        ctx.vars.noticeId = row.noticeId
      },
    },
    {
      id: 'get',
      description: '按 id 获取通知详情',
      method: 'GET',
      path: (ctx) => `/system/notice/${ctx.vars.noticeId}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '修改通知标题',
      method: 'PUT',
      path: '/system/notice',
      body: (ctx) => ({ noticeId: ctx.vars.noticeId, noticeTitle: TITLE, noticeType: '2', status: '0', noticeContent: 'QA测试内容-改' }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除通知',
      method: 'DELETE',
      path: (ctx) => `/system/notice/${ctx.vars.noticeId}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认通知已删除',
      method: 'GET',
      path: '/system/notice/list',
      query: { pageNum: 1, pageSize: 10, noticeTitle: TITLE },
      response: { schema: paged(noticeRow) },
      after: (data) => {
        if ((data.rows as any[]).some((r) => r.noticeTitle === TITLE)) throw new Error(`删除后仍查到 ${TITLE}`)
      },
    },
  ],
})

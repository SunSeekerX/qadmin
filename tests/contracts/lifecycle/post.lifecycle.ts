import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, paged, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 岗位 CRUD 闭环：create→反查 id→get→update→delete→确认已删
// create 接口不回 id（RuoYi 风格），靠唯一 postCode(qa_test_ 前缀) 反查
const CODE = `${TEST_PREFIX}post`
const postRow = z.object({ postId: z.number(), postCode: z.string(), postName: z.string() }).passthrough()

export default defineLifecycle({
  module: 'base.post',
  steps: [
    {
      id: 'create',
      description: '新增岗位',
      method: 'POST',
      path: '/system/post',
      body: { postCode: CODE, postName: 'QA测试岗位', postSort: 99, status: '0' },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按 postCode 反查新增岗位 id',
      method: 'GET',
      path: '/system/post/list',
      query: { pageNum: 1, pageSize: 10, postCode: CODE },
      response: { schema: paged(postRow) },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((r) => r.postCode === CODE)
        if (!row) throw new Error(`反查不到新增岗位 ${CODE}`)
        ctx.vars.postId = row.postId
      },
    },
    {
      id: 'get',
      description: '按 id 获取岗位详情',
      method: 'GET',
      path: (ctx) => `/system/post/${ctx.vars.postId}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '修改岗位名称',
      method: 'PUT',
      path: '/system/post',
      body: (ctx) => ({ postId: ctx.vars.postId, postCode: CODE, postName: 'QA测试岗位-改', postSort: 88, status: '1' }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除岗位',
      method: 'DELETE',
      path: (ctx) => `/system/post/${ctx.vars.postId}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认岗位已删除(列表查不到)',
      method: 'GET',
      path: '/system/post/list',
      query: { pageNum: 1, pageSize: 10, postCode: CODE },
      response: { schema: paged(postRow) },
      after: (data) => {
        const still = (data.rows as any[]).some((r) => r.postCode === CODE)
        if (still) throw new Error(`删除后仍能查到 ${CODE}`)
      },
    },
  ],
})

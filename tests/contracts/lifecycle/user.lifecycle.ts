import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, paged, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 用户 CRUD 闭环：create→反查 id(按 userName)→get→update→delete→确认删除
// 不碰超级管理员(userId=1)，自建 qa_test_ 用户
const NAME = `${TEST_PREFIX}user`
const userRow = z.object({ userId: z.number(), userName: z.string() }).passthrough()

export default defineLifecycle({
  module: 'base.user',
  steps: [
    {
      id: 'create',
      description: '新增用户',
      method: 'POST',
      path: '/system/user',
      body: { userName: NAME, nickName: 'QA用户', password: 'Test123456', status: '0', postIds: [], roleIds: [] },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按 userName 反查新增用户 id',
      method: 'GET',
      path: '/system/user/list',
      query: { pageNum: 1, pageSize: 10, userName: NAME },
      response: { schema: paged(userRow) },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((r) => r.userName === NAME)
        if (!row) throw new Error(`反查不到新增用户 ${NAME}`)
        ctx.vars.userId = row.userId
      },
    },
    {
      id: 'get',
      description: '按 id 获取用户详情',
      method: 'GET',
      path: (ctx) => `/system/user/${ctx.vars.userId}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '修改用户昵称',
      method: 'PUT',
      path: '/system/user',
      body: (ctx) => ({ userId: ctx.vars.userId, userName: NAME, nickName: 'QA用户-改', status: '1', postIds: [], roleIds: [] }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除用户',
      method: 'DELETE',
      path: (ctx) => `/system/user/${ctx.vars.userId}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认用户已删除',
      method: 'GET',
      path: '/system/user/list',
      query: { pageNum: 1, pageSize: 10, userName: NAME },
      response: { schema: paged(userRow) },
      after: (data) => {
        if ((data.rows as any[]).some((r) => r.userName === NAME)) throw new Error(`删除后仍查到 ${NAME}`)
      },
    },
  ],
})

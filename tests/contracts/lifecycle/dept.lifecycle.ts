import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, listish, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 部门 CRUD 闭环：建在根部门(parentId=1，init.sql 顶级)下作叶子，删除前无子部门，可正常删
// dept list 返回 data 数组(非分页)，按 deptName 反查 id
const NAME = `${TEST_PREFIX}dept`
const deptRow = z.object({ deptId: z.number(), deptName: z.string() }).passthrough()

export default defineLifecycle({
  module: 'base.dept',
  steps: [
    {
      id: 'create',
      description: '新增部门(根下叶子)',
      method: 'POST',
      path: '/system/dept',
      body: { deptName: NAME, orderNum: 99, status: '0', parentId: 1 },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按 deptName 反查新增部门 id',
      method: 'GET',
      path: '/system/dept/list',
      query: { deptName: NAME },
      response: { schema: listish(deptRow) },
      after: (data, ctx) => {
        const arr = (Array.isArray(data) ? data : data.rows ?? data.data ?? []) as any[]
        const row = arr.find((r) => r.deptName === NAME)
        if (!row) throw new Error(`反查不到新增部门 ${NAME}`)
        ctx.vars.deptId = row.deptId
      },
    },
    {
      id: 'get',
      description: '按 id 获取部门详情',
      method: 'GET',
      path: (ctx) => `/system/dept/${ctx.vars.deptId}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '修改部门名称',
      method: 'PUT',
      path: '/system/dept',
      body: (ctx) => ({ deptId: ctx.vars.deptId, deptName: `${NAME}-改`, orderNum: 88, status: '0', parentId: 1 }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除部门',
      method: 'DELETE',
      path: (ctx) => `/system/dept/${ctx.vars.deptId}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认部门已删除',
      method: 'GET',
      path: '/system/dept/list',
      query: { deptName: NAME },
      response: { schema: listish(deptRow) },
      after: (data) => {
        const arr = (Array.isArray(data) ? data : data.rows ?? data.data ?? []) as any[]
        if (arr.some((r) => r.deptName === NAME)) throw new Error(`删除后仍查到 ${NAME}`)
      },
    },
  ],
})

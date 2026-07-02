import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, paged, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 角色 CRUD 闭环：不碰 admin 角色(roleId=1)，自建 qa_test_ 角色
const KEY = `${TEST_PREFIX}role`
const NAME = `${TEST_PREFIX}角色`
const roleRow = z.object({ roleId: z.number(), roleName: z.string(), roleKey: z.string() }).passthrough()

export default defineLifecycle({
  module: 'base.role',
  steps: [
    {
      id: 'create',
      description: '新增角色',
      method: 'POST',
      path: '/system/role',
      body: { roleName: NAME, roleKey: KEY, roleSort: 99, status: '0', menuCheckStrictly: true, deptCheckStrictly: true, menuIds: [] },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按 roleName 反查新增角色 id',
      method: 'GET',
      path: '/system/role/list',
      query: { pageNum: 1, pageSize: 10, roleName: NAME },
      response: { schema: paged(roleRow) },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((r) => r.roleKey === KEY)
        if (!row) throw new Error(`反查不到新增角色 ${KEY}`)
        ctx.vars.roleId = row.roleId
      },
    },
    {
      id: 'get',
      description: '按 id 获取角色详情',
      method: 'GET',
      path: (ctx) => `/system/role/${ctx.vars.roleId}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '修改角色名称',
      method: 'PUT',
      path: '/system/role',
      body: (ctx) => ({ roleId: ctx.vars.roleId, roleName: `${NAME}-改`, roleKey: KEY, roleSort: 88, status: '0', menuCheckStrictly: true, deptCheckStrictly: true, menuIds: [] }),
      response: { schema: ok() },
    },
    {
      id: 'change_status',
      description: '停用角色',
      method: 'PUT',
      path: '/system/role/changeStatus',
      body: (ctx) => ({ roleId: ctx.vars.roleId, status: '1' }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除角色',
      method: 'DELETE',
      path: (ctx) => `/system/role/${ctx.vars.roleId}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认角色已删除',
      method: 'GET',
      path: '/system/role/list',
      query: { pageNum: 1, pageSize: 10, roleName: NAME },
      response: { schema: paged(roleRow) },
      after: (data) => {
        if ((data.rows as any[]).some((r) => r.roleKey === KEY)) throw new Error(`删除后仍查到 ${KEY}`)
      },
    },
  ],
})

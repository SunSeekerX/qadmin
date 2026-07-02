import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, listish, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 菜单 CRUD 闭环：建顶级目录(parentId=0, menuType=M)作叶子，无子菜单可正常删
// menu list 返回 data 数组(树/平铺)，按 menuName 反查 id
const NAME = `${TEST_PREFIX}menu`
const menuRow = z.object({ menuId: z.number(), menuName: z.string() }).passthrough()

const findId = (data: any, ctx: any) => {
  const arr = (Array.isArray(data) ? data : data.rows ?? data.data ?? []) as any[]
  const row = arr.find((r) => r.menuName === NAME)
  if (!row) throw new Error(`反查不到新增菜单 ${NAME}`)
  ctx.vars.menuId = row.menuId
}

export default defineLifecycle({
  module: 'base.menu',
  steps: [
    {
      id: 'create',
      description: '新增菜单(顶级目录)',
      method: 'POST',
      path: '/system/menu',
      body: { menuName: NAME, orderNum: 99, menuType: 'M', parentId: 0 },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按 menuName 反查新增菜单 id',
      method: 'GET',
      path: '/system/menu/list',
      query: { menuName: NAME },
      response: { schema: listish(menuRow) },
      after: findId,
    },
    {
      id: 'get',
      description: '按 id 获取菜单详情',
      method: 'GET',
      path: (ctx) => `/system/menu/${ctx.vars.menuId}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '修改菜单名称',
      method: 'PUT',
      path: '/system/menu',
      body: (ctx) => ({ menuId: ctx.vars.menuId, menuName: `${NAME}-改`, orderNum: 88, menuType: 'M', parentId: 0 }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除菜单',
      method: 'DELETE',
      path: (ctx) => `/system/menu/${ctx.vars.menuId}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认菜单已删除',
      method: 'GET',
      path: '/system/menu/list',
      query: { menuName: NAME },
      response: { schema: listish(menuRow) },
      after: (data) => {
        const arr = (Array.isArray(data) ? data : data.rows ?? data.data ?? []) as any[]
        if (arr.some((r) => r.menuName === NAME)) throw new Error(`删除后仍查到 ${NAME}`)
      },
    },
  ],
})

import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, paged, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

const NAME = `${TEST_PREFIX}package`
const rowSchema = z.object({ packageId: z.number(), name: z.string() }).passthrough()

export default defineLifecycle({
  module: 'system.tenant_package',
  steps: [
    {
      id: 'create',
      description: '新增租户套餐',
      method: 'POST',
      path: '/system/tenant-package',
      body: { name: NAME, status: '0', menuIds: [] },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按名称反查套餐 id',
      method: 'GET',
      path: '/system/tenant-package/list',
      query: { pageNum: 1, pageSize: 10, name: NAME },
      response: { schema: paged(rowSchema) },
      after: (data, ctx) => {
        const row = (data.rows as Array<{ packageId: number; name: string }>).find((item) => item.name === NAME)
        if (!row) throw new Error(`反查不到新增套餐 ${NAME}`)
        ctx.vars.packageId = row.packageId
      },
    },
    {
      id: 'get',
      description: '按 id 获取套餐详情',
      method: 'GET',
      path: (ctx) => `/system/tenant-package/${ctx.vars.packageId}`,
      response: { schema: dataObj(z.object({ packageId: z.number(), name: z.string(), menuIds: z.array(z.number()) }).passthrough()) },
    },
    {
      id: 'update',
      description: '修改套餐名称',
      method: 'PUT',
      path: '/system/tenant-package',
      body: (ctx) => ({ packageId: ctx.vars.packageId, name: `${NAME}_updated`, status: '0', menuIds: [] }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除套餐',
      method: 'DELETE',
      path: (ctx) => `/system/tenant-package/${ctx.vars.packageId}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认套餐已删除',
      method: 'GET',
      path: '/system/tenant-package/list',
      query: { pageNum: 1, pageSize: 10, name: NAME },
      response: { schema: paged(rowSchema) },
      after: (data) => {
        if ((data.rows as Array<{ name: string }>).some((item) => item.name.startsWith(NAME))) {
          throw new Error(`删除后仍查到套餐 ${NAME}`)
        }
      },
    },
  ],
})

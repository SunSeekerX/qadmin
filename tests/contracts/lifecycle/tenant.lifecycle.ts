import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, paged, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

const NAME = `${TEST_PREFIX}tenant`
const USERNAME = `${TEST_PREFIX}tenant_admin`
const rowSchema = z.object({ tenantId: z.number(), name: z.string() }).passthrough()

export default defineLifecycle({
  module: 'system.tenant',
  steps: [
    {
      id: 'create',
      description: '新增租户',
      method: 'POST',
      path: '/system/tenant',
      body: {
        name: NAME,
        contactName: 'QA Tenant',
        contactMobile: '13800138000',
        website: null,
        status: '0',
        packageId: 1,
        expireTime: null,
        accountCount: 0,
        username: USERNAME,
        password: 'Test123456',
      },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按名称反查租户 id',
      method: 'GET',
      path: '/system/tenant/list',
      query: { pageNum: 1, pageSize: 10, name: NAME },
      response: { schema: paged(rowSchema) },
      after: (data, ctx) => {
        const row = (data.rows as Array<{ tenantId: number; name: string }>).find((item) => item.name === NAME)
        if (!row) throw new Error(`反查不到租户 ${NAME}`)
        ctx.vars.id = row.tenantId
      },
    },
    {
      id: 'get',
      description: '读取租户详情',
      method: 'GET',
      path: (ctx) => `/system/tenant/${ctx.vars.id}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '修改租户联系人',
      method: 'PUT',
      path: '/system/tenant',
      body: (ctx) => ({
        tenantId: ctx.vars.id,
        name: NAME,
        contactName: 'QA Tenant Updated',
        contactMobile: '13800138001',
        website: null,
        status: '1',
        packageId: 1,
        expireTime: null,
        accountCount: 0,
        username: USERNAME,
        password: 'Test123456',
      }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除租户',
      method: 'DELETE',
      path: (ctx) => `/system/tenant/${ctx.vars.id}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认租户已删除',
      method: 'GET',
      path: '/system/tenant/list',
      query: { pageNum: 1, pageSize: 10, name: NAME },
      response: { schema: paged(rowSchema) },
      after: (data) => {
        if ((data.rows as Array<{ name: string }>).some((item) => item.name === NAME)) throw new Error(`删除后仍查到租户 ${NAME}`)
      },
    },
  ],
})

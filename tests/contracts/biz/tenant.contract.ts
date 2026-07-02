import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, dataObj, unauthorized, validationError } from '@/lib/schemas'

const tenantRow = z.object({ tenantId: z.number(), name: z.string() }).passthrough()
const packageRow = z.object({ packageId: z.number(), name: z.string() }).passthrough()

export default defineContract({
  module: 'system.tenant',
  endpoints: [
    {
      id: 'tenant_simple_list',
      method: 'GET',
      path: '/system/tenant/simple-list',
      description: '登录页租户下拉',
      auth: 'none',
      response: { status: 200, schema: dataObj(z.array(tenantRow)) },
    },
    {
      id: 'tenant_id_by_website',
      method: 'GET',
      path: '/system/tenant/get-id-by-website',
      description: '按域名查租户编号',
      auth: 'none',
      request: { query: { website: 'qa-test-not-exist.local' } },
      response: { status: 200, schema: dataObj(z.number().nullable()) },
    },
    {
      id: 'tenant_id_by_name',
      method: 'GET',
      path: '/system/tenant/get-id-by-name',
      description: '按租户名查租户编号',
      auth: 'none',
      request: { query: { name: 'qa-test-not-exist-name' } },
      response: { status: 200, schema: dataObj(z.number().nullable()) },
    },
    {
      id: 'tenant_list',
      method: 'GET',
      path: '/system/tenant/list',
      description: '分页查询租户',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged(tenantRow) },
    },
    {
      id: 'tenant_detail',
      method: 'GET',
      path: '/system/tenant/:id',
      description: '租户详情',
      auth: 'admin',
      response: { status: 200, schema: dataObj(z.object({ tenantId: z.number(), name: z.string() }).passthrough()) },
    },
    {
      id: 'tenant_list_no_token',
      method: 'GET',
      path: '/system/tenant/list',
      description: '无 token 查询租户应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'tenant_register_validation',
      method: 'POST',
      path: '/system/tenant/register',
      description: '租户注册缺必填应校验失败',
      auth: 'none',
      expect: 'validation',
      request: { body: { name: 'qa' } },
      response: { status: 400, schema: validationError() },
    },

    {
      id: 'package_enabled_list',
      method: 'GET',
      path: '/system/tenant-package/enabled-list',
      description: '启用套餐列表',
      auth: 'admin',
      response: { status: 200, schema: dataObj(z.array(packageRow)) },
    },
    {
      id: 'package_list',
      method: 'GET',
      path: '/system/tenant-package/list',
      description: '分页查询套餐',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged(packageRow) },
    },
    {
      id: 'package_detail',
      method: 'GET',
      path: '/system/tenant-package/:id',
      description: '套餐详情',
      auth: 'admin',
      response: { status: 200, schema: dataObj(z.object({ packageId: z.number(), name: z.string(), menuIds: z.array(z.number()) }).passthrough()) },
    },
    {
      id: 'package_list_no_token',
      method: 'GET',
      path: '/system/tenant-package/list',
      description: '无 token 查询套餐应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'package_add_validation',
      method: 'POST',
      path: '/system/tenant-package',
      description: '新增套餐缺必填应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: {} },
      response: { status: 400, schema: validationError() },
    },
  ],
})

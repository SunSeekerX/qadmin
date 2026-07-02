import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, dataObj, unauthorized, validationError } from '@/lib/schemas'

const roleRow = z.object({ roleId: z.number(), roleName: z.string() }).passthrough()

export default defineContract({
  module: 'base.role',
  endpoints: [
    {
      id: 'list_roles',
      method: 'GET',
      path: '/system/role/list',
      description: '分页查询角色列表',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged(roleRow) },
    },
    {
      id: 'get_role_by_id',
      method: 'GET',
      path: '/system/role/:roleId',
      description: '按 ID 获取角色详情',
      auth: 'admin',
      response: { status: 200, schema: dataObj() },
    },
    // ===== 写操作闭环见 contracts/lifecycle/role.lifecycle.ts =====
    {
      id: 'list_roles_no_token',
      method: 'GET',
      path: '/system/role/list',
      description: '无 token 查询角色应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'add_role_validation',
      method: 'POST',
      path: '/system/role',
      description: '新增角色缺必填字段应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { roleName: '' } },
      response: { status: 400, schema: validationError() },
    },
  ],
})

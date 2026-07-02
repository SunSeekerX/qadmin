import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, dataObj, bizError, unauthorized, validationError } from '@/lib/schemas'

const userRow = z.object({ userId: z.number(), userName: z.string() }).passthrough()

export default defineContract({
  module: 'base.user',
  endpoints: [
    {
      id: 'list_users',
      method: 'GET',
      path: '/system/user/list',
      description: '分页查询用户列表',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged(userRow) },
    },
    {
      id: 'list_users_filter',
      method: 'GET',
      path: '/system/user/list',
      description: '按用户名筛选',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10, userName: 'admin' } },
      response: { status: 200, schema: paged(userRow) },
    },
    {
      id: 'get_profile',
      method: 'GET',
      path: '/system/user/profile',
      description: '获取当前用户个人信息',
      auth: 'admin',
      response: { status: 200, schema: dataObj() },
    },
    {
      id: 'get_user_by_id',
      method: 'GET',
      path: '/system/user/:userId',
      description: '按 ID 获取用户详情（真实 id 自动解析）',
      auth: 'admin',
      response: { status: 200, schema: dataObj() },
    },
    {
      id: 'get_auth_role',
      method: 'GET',
      path: '/system/user/authRole/:userId',
      description: '获取用户的角色授权',
      auth: 'admin',
      response: { status: 200, schema: dataObj() },
    },
    {
      id: 'create_user_duplicate',
      method: 'POST',
      path: '/system/user',
      description: '创建重复用户名(admin)应业务失败',
      auth: 'admin',
      request: { body: { userName: 'admin', nickName: 'dup', password: 'Test123456', status: '0', postIds: [], roleIds: [] } },
      response: { status: 200, schema: bizError() },
    },

    // ===== 写操作闭环见 contracts/lifecycle/user.lifecycle.ts =====
    {
      id: 'list_users_no_token',
      method: 'GET',
      path: '/system/user/list',
      description: '无 token 查询用户应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'add_user_validation',
      method: 'POST',
      path: '/system/user',
      description: '新增用户缺必填字段应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { nickName: 'x' } },
      response: { status: 400, schema: validationError() },
    },
  ],
})

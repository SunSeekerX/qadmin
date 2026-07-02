import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { dataObj } from '@/lib/schemas'

// 登录态相关：getInfo 返回当前用户身份/权限/角色；getRouters 返回菜单路由
export default defineContract({
  module: 'base.auth',
  endpoints: [
    {
      id: 'get_info',
      method: 'GET',
      path: '/getInfo',
      description: '获取当前登录用户信息（权限/角色/用户）',
      auth: 'admin',
      response: {
        status: 200,
        schema: z.object({
          code: z.literal(200),
          msg: z.string(),
          data: z.object({
            permissions: z.array(z.string()),
            roles: z.array(z.string()),
            user: z.object({ userName: z.string() }).passthrough(),
          }).passthrough(),
        }).passthrough(),
      },
    },
    {
      id: 'get_routers',
      method: 'GET',
      path: '/getRouters',
      description: '获取当前用户菜单路由',
      auth: 'admin',
      response: { status: 200, schema: dataObj(z.array(z.any())) },
    },
  ],
})

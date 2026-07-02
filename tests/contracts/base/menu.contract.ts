import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { listish, dataObj, unauthorized, validationError } from '@/lib/schemas'

export default defineContract({
  module: 'base.menu',
  endpoints: [
    {
      id: 'list_menus',
      method: 'GET',
      path: '/system/menu/list',
      description: '查询菜单列表（树）',
      auth: 'admin',
      response: { status: 200, schema: listish(z.object({ menuId: z.number() }).passthrough()) },
    },
    {
      id: 'menu_treeselect',
      method: 'GET',
      path: '/system/menu/treeselect',
      description: '菜单下拉树',
      auth: 'admin',
      response: { status: 200, schema: dataObj(z.array(z.any())) },
    },
    {
      id: 'get_menu_by_id',
      method: 'GET',
      path: '/system/menu/:menuId',
      description: '按 ID 获取菜单详情',
      auth: 'admin',
      response: { status: 200, schema: dataObj() },
    },
    {
      id: 'list_menus_no_token',
      method: 'GET',
      path: '/system/menu/list',
      description: '无 token 查询菜单应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'add_menu_validation',
      method: 'POST',
      path: '/system/menu',
      description: '新增菜单缺必填应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { orderNum: 'abc' } },
      response: { status: 400, schema: validationError() },
    },
  ],
})

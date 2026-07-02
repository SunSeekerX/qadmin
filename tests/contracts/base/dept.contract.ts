import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { listish, dataObj, unauthorized, validationError } from '@/lib/schemas'

export default defineContract({
  module: 'base.dept',
  endpoints: [
    {
      id: 'list_depts',
      method: 'GET',
      path: '/system/dept/list',
      description: '查询部门列表（树）',
      auth: 'admin',
      response: { status: 200, schema: listish(z.object({ deptId: z.number() }).passthrough()) },
    },
    {
      id: 'get_dept_by_id',
      method: 'GET',
      path: '/system/dept/:deptId',
      description: '按 ID 获取部门详情',
      auth: 'admin',
      response: { status: 200, schema: dataObj() },
    },
    {
      id: 'list_depts_no_token',
      method: 'GET',
      path: '/system/dept/list',
      description: '无 token 查询部门应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'add_dept_validation',
      method: 'POST',
      path: '/system/dept',
      description: '新增部门缺必填应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { orderNum: 'abc' } },
      response: { status: 400, schema: validationError() },
    },
  ],
})

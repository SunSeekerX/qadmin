import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, dataObj, unauthorized, validationError, bizError } from '@/lib/schemas'

export default defineContract({
  module: 'base.config',
  endpoints: [
    {
      id: 'list_config',
      method: 'GET',
      path: '/system/config/list',
      description: '分页查询参数配置',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged(z.object({ configId: z.number(), configKey: z.string() }).passthrough()) },
    },
    {
      id: 'get_config_by_id',
      method: 'GET',
      path: '/system/config/:configId',
      description: '按 ID 获取参数配置',
      auth: 'admin',
      response: { status: 200, schema: dataObj() },
    },
    {
      id: 'list_config_no_token',
      method: 'GET',
      path: '/system/config/list',
      description: '无 token 查询参数应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'add_config_validation',
      method: 'POST',
      path: '/system/config',
      description: '新增参数缺必填应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { configName: '' } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'add_config_duplicate',
      method: 'POST',
      path: '/system/config',
      description: '新增重复 configKey(sys.user.initPassword)应业务失败',
      auth: 'admin',
      expect: 'bizError',
      request: { body: { configName: 'dup', configKey: 'sys.user.initPassword', configValue: 'x', configType: 'N' } },
      response: { status: 200, schema: bizError() },
    },
  ],
})

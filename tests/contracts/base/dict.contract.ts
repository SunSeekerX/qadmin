import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, dataObj, unauthorized, validationError, bizError } from '@/lib/schemas'

export default defineContract({
  module: 'base.dict',
  endpoints: [
    {
      id: 'list_dict_type',
      method: 'GET',
      path: '/system/dict/type/list',
      description: '分页查询字典类型',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged(z.object({ dictId: z.number(), dictType: z.string() }).passthrough()) },
    },
    {
      id: 'list_dict_data',
      method: 'GET',
      path: '/system/dict/data/list',
      description: '分页查询字典数据（dictType 必填，后端 DTO 强约束）',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10, dictType: 'sys_normal_disable' } },
      response: { status: 200, schema: paged(z.object({ dictCode: z.number() }).passthrough()) },
    },
    {
      id: 'get_dicts_by_type',
      method: 'GET',
      path: '/system/dict/data/type/sys_normal_disable',
      description: '按字典类型取字典数据（内置 sys_normal_disable）',
      auth: 'admin',
      response: { status: 200, schema: dataObj(z.array(z.any())) },
    },
    {
      id: 'dict_optionselect',
      method: 'GET',
      path: '/system/dict/type/optionselect',
      description: '字典类型下拉',
      auth: 'admin',
      response: { status: 200, schema: dataObj(z.array(z.any())) },
    },
    {
      id: 'list_dict_type_no_token',
      method: 'GET',
      path: '/system/dict/type/list',
      description: '无 token 查询字典类型应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'add_dict_type_validation',
      method: 'POST',
      path: '/system/dict/type',
      description: '新增字典类型缺必填应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { dictName: 123 } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'add_dict_type_duplicate',
      method: 'POST',
      path: '/system/dict/type',
      description: '新增重复 dictType(sys_normal_disable)应业务失败',
      auth: 'admin',
      expect: 'bizError',
      request: { body: { dictName: 'dup', dictType: 'sys_normal_disable', status: '0' } },
      response: { status: 200, schema: bizError() },
    },
  ],
})

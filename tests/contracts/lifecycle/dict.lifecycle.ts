import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, paged, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 字典 CRUD 闭环：先建字典类型，再在该类型下建字典数据，
// 然后逐一 update/delete，最后删类型，确认级联清理。dict-data 的 dictType 是外键。
const TYPE = `${TEST_PREFIX}type`
const TYPE_NAME = `${TEST_PREFIX}字典`
const typeRow = z.object({ dictId: z.number(), dictType: z.string() }).passthrough()
const dataRow = z.object({ dictCode: z.number(), dictValue: z.string() }).passthrough()

export default defineLifecycle({
  module: 'base.dict',
  steps: [
    {
      id: 'create_type',
      description: '新增字典类型',
      method: 'POST',
      path: '/system/dict/type',
      body: { dictName: TYPE_NAME, dictType: TYPE, status: '0' },
      response: { schema: ok() },
    },
    {
      id: 'find_type_id',
      description: '按 dictType 反查类型 id',
      method: 'GET',
      path: '/system/dict/type/list',
      query: { pageNum: 1, pageSize: 10, dictType: TYPE },
      response: { schema: paged(typeRow) },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((r) => r.dictType === TYPE)
        if (!row) throw new Error(`反查不到字典类型 ${TYPE}`)
        ctx.vars.dictId = row.dictId
      },
    },
    {
      id: 'create_data',
      description: '在该类型下新增字典数据',
      method: 'POST',
      path: '/system/dict/data',
      body: { dictSort: 0, dictLabel: 'QA标签', dictValue: 'qa_val', status: '0', dictType: TYPE },
      response: { schema: ok() },
    },
    {
      id: 'find_data_code',
      description: '反查字典数据 dictCode',
      method: 'GET',
      path: '/system/dict/data/list',
      query: { pageNum: 1, pageSize: 10, dictType: TYPE },
      response: { schema: paged(dataRow) },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((r) => r.dictValue === 'qa_val')
        if (!row) throw new Error('反查不到字典数据 qa_val')
        ctx.vars.dictCode = row.dictCode
      },
    },
    {
      id: 'update_data',
      description: '修改字典数据标签',
      method: 'PUT',
      path: '/system/dict/data',
      body: (ctx) => ({ dictCode: ctx.vars.dictCode, dictSort: 1, dictLabel: 'QA标签-改', dictValue: 'qa_val', status: '0', dictType: TYPE }),
      response: { schema: ok() },
    },
    {
      id: 'delete_data',
      description: '删除字典数据',
      method: 'DELETE',
      path: (ctx) => `/system/dict/data/${ctx.vars.dictCode}`,
      response: { schema: ok() },
    },
    {
      id: 'update_type',
      description: '修改字典类型名称',
      method: 'PUT',
      path: '/system/dict/type',
      body: (ctx) => ({ dictId: ctx.vars.dictId, dictName: `${TYPE_NAME}-改`, dictType: TYPE, status: '0' }),
      response: { schema: ok() },
    },
    {
      id: 'delete_type',
      description: '删除字典类型',
      method: 'DELETE',
      path: (ctx) => `/system/dict/type/${ctx.vars.dictId}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认字典类型已删除',
      method: 'GET',
      path: '/system/dict/type/list',
      query: { pageNum: 1, pageSize: 10, dictType: TYPE },
      response: { schema: paged(typeRow) },
      after: (data) => {
        if ((data.rows as any[]).some((r) => r.dictType === TYPE)) throw new Error(`删除后仍查到 ${TYPE}`)
      },
    },
  ],
})

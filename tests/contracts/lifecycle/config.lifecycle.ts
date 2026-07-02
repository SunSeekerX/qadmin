import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, paged, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 参数配置 CRUD 闭环：configKey 查重，自建 qa_test_ 键
const KEY = `${TEST_PREFIX}config_key`
const NAME = `${TEST_PREFIX}参数`
const configRow = z.object({ configId: z.number(), configKey: z.string() }).passthrough()

export default defineLifecycle({
  module: 'base.config',
  steps: [
    {
      id: 'create',
      description: '新增参数',
      method: 'POST',
      path: '/system/config',
      body: { configName: NAME, configKey: KEY, configValue: 'qa_val', configType: 'N' },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按 configKey 反查参数 id',
      method: 'GET',
      path: '/system/config/list',
      query: { pageNum: 1, pageSize: 10, configKey: KEY },
      response: { schema: paged(configRow) },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((r) => r.configKey === KEY)
        if (!row) throw new Error(`反查不到参数 ${KEY}`)
        ctx.vars.configId = row.configId
      },
    },
    {
      id: 'get',
      description: '按 id 获取参数详情',
      method: 'GET',
      path: (ctx) => `/system/config/${ctx.vars.configId}`,
      response: { schema: dataObj() },
    },
    {
      id: 'get_by_key',
      description: '按 configKey 获取参数值',
      method: 'GET',
      path: `/system/config/configKey/${KEY}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '修改参数值',
      method: 'PUT',
      path: '/system/config',
      body: (ctx) => ({ configId: ctx.vars.configId, configName: `${NAME}-改`, configKey: KEY, configValue: 'qa_val_2', configType: 'N' }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除参数',
      method: 'DELETE',
      path: (ctx) => `/system/config/${ctx.vars.configId}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认参数已删除',
      method: 'GET',
      path: '/system/config/list',
      query: { pageNum: 1, pageSize: 10, configKey: KEY },
      response: { schema: paged(configRow) },
      after: (data) => {
        if ((data.rows as any[]).some((r) => r.configKey === KEY)) throw new Error(`删除后仍查到 ${KEY}`)
      },
    },
  ],
})

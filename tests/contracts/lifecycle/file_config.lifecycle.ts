import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, paged, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

const NAME = `${TEST_PREFIX}file_cfg`
const rowSchema = z.object({ id: z.number(), name: z.string() }).passthrough()

export default defineLifecycle({
  module: 'infra.file_config',
  steps: [
    {
      id: 'create',
      description: '新增本地文件存储配置',
      method: 'POST',
      path: '/infra/file/config',
      body: { name: NAME, storage: 'local', config: { basePath: '/tmp/qadmin-upload', domain: '/upload' }, master: '0' },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按名称反查文件配置 id',
      method: 'GET',
      path: '/infra/file/config/list',
      query: { pageNum: 1, pageSize: 10, name: NAME },
      response: { schema: paged(rowSchema) },
      after: (data, ctx) => {
        const row = (data.rows as Array<{ id: number; name: string }>).find((item) => item.name === NAME)
        if (!row) throw new Error(`反查不到文件配置 ${NAME}`)
        ctx.vars.id = row.id
      },
    },
    {
      id: 'set_master',
      description: '设为主配置',
      method: 'PUT',
      path: (ctx) => `/infra/file/config/${ctx.vars.id}/master`,
      response: { schema: ok() },
    },
    {
      id: 'verify_master',
      description: '确认主配置切换生效',
      method: 'GET',
      path: '/infra/file/config/list',
      query: { pageNum: 1, pageSize: 20 },
      response: { schema: paged(z.object({ id: z.number(), master: z.string() }).passthrough()) },
      after: (data, ctx) => {
        const row = (data.rows as Array<{ id: number; master: string }>).find((item) => item.id === ctx.vars.id)
        if (!row || row.master !== '1') throw new Error(`主配置未切换成功: ${JSON.stringify(row)}`)
      },
    },
    {
      id: 'update',
      description: '修改文件配置名称',
      method: 'PUT',
      path: '/infra/file/config',
      body: (ctx) => ({ id: ctx.vars.id, name: `${NAME}_updated`, storage: 'local', config: { basePath: '/tmp/qadmin-upload', domain: '/upload' }, master: '0' }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除文件配置',
      method: 'DELETE',
      path: (ctx) => `/infra/file/config/${ctx.vars.id}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认文件配置已删除',
      method: 'GET',
      path: '/infra/file/config/list',
      query: { pageNum: 1, pageSize: 10, name: NAME },
      response: { schema: paged(rowSchema) },
      after: (data) => {
        if ((data.rows as Array<{ name: string }>).some((item) => item.name.startsWith(NAME))) {
          throw new Error(`删除后仍查到文件配置 ${NAME}`)
        }
      },
    },
  ],
})

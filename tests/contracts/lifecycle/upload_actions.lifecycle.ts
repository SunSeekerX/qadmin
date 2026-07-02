import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, paged } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

const FILE_CFG = `${TEST_PREFIX}upload_cfg`

export default defineLifecycle({
  module: 'infra.upload_actions',
  steps: [
    {
      id: 'create_upload_config',
      description: '创建本地主文件配置',
      method: 'POST',
      path: '/infra/file/config',
      body: { name: FILE_CFG, storage: 'local', config: { basePath: '/tmp/qadmin-upload', domain: '/upload' }, master: '1' },
      response: { schema: ok() },
    },
    {
      id: 'find_upload_config_id',
      description: '反查本地主文件配置 id',
      method: 'GET',
      path: '/infra/file/config/list',
      query: { pageNum: 1, pageSize: 10, name: FILE_CFG },
      response: { schema: paged(z.object({ id: z.number(), name: z.string() }).passthrough()) },
      after: (data, ctx) => {
        const row = (data.rows as Array<{ id: number; name: string }>).find((item) => item.name === FILE_CFG)
        if (!row) throw new Error(`反查不到上传配置 ${FILE_CFG}`)
        ctx.vars.fileConfigId = row.id
      },
    },
    {
      id: 'upload_avatar',
      description: '上传头像文件',
      method: 'POST',
      path: '/system/user/profile/avatar',
      rawBody: (() => {
        const form = new FormData()
        form.append('avatarfile', new Blob([Buffer.from('fake-png-content')], { type: 'image/png' }), 'avatar.png')
        return form
      })(),
      response: { schema: z.object({ code: z.number(), msg: z.string(), data: z.object({ imgUrl: z.string() }).passthrough() }).passthrough() },
    },
    {
      id: 'upload_file',
      description: '上传普通文件',
      method: 'POST',
      path: '/infra/file/upload',
      rawBody: (() => {
        const form = new FormData()
        form.append('file', new Blob([Buffer.from('qa-file-content')], { type: 'text/plain' }), 'qa.txt')
        return form
      })(),
      response: { schema: z.object({ code: z.number(), msg: z.string(), data: z.object({ id: z.number(), url: z.string() }).passthrough() }).passthrough() },
      after: (data, ctx) => {
        if (!data?.id) throw new Error(`文件上传失败: 无 id`)
        ctx.vars.fileId = data.id
      },
    },
    {
      id: 'delete_file',
      description: '删除上传的文件',
      method: 'DELETE',
      path: (ctx) => `/infra/file/${ctx.vars.fileId}`,
      response: { schema: ok() },
    },
    {
      id: 'delete_upload_config',
      description: '删除本地主文件配置',
      method: 'DELETE',
      path: (ctx) => `/infra/file/config/${ctx.vars.fileConfigId}`,
      response: { schema: ok() },
    },
  ],
})

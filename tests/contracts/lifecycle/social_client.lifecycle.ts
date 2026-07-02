import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

const NAME = `${TEST_PREFIX}social`
const TYPE = `${TEST_PREFIX}social_type`
const row = z.object({ id: z.number(), name: z.string() }).passthrough()
const pagedRow = z.object({ code: z.literal(200), data: z.object({ rows: z.array(row), total: z.number() }).passthrough() }).passthrough()

export default defineLifecycle({
  module: 'system.social_client',
  steps: [
    {
      id: 'create',
      description: '新增社交客户端',
      method: 'POST',
      path: '/system/social/client',
      body: {
        name: NAME,
        type: TYPE,
        clientId: 'client-id',
        clientSecret: 'client-secret',
        authorizeUrl: 'https://example.com/oauth/authorize',
        tokenUrl: 'https://example.com/oauth/token',
        userInfoUrl: 'https://example.com/oauth/userinfo',
        scope: 'profile',
        openidField: 'id',
        nicknameField: 'name',
        avatarField: 'avatar',
        status: '0',
      },
      response: { schema: ok() },
    },
    {
      id: 'find_id',
      description: '按名称反查社交客户端 id',
      method: 'GET',
      path: '/system/social/client/list',
      query: { pageNum: 1, pageSize: 10, name: NAME },
      response: { schema: pagedRow },
      after: (data, ctx) => {
        const row = (data.rows as Array<{ id: number; name: string }>).find((item) => item.name === NAME)
        if (!row) throw new Error(`反查不到社交客户端 ${NAME}`)
        ctx.vars.id = row.id
      },
    },
    {
      id: 'get',
      description: '读取社交客户端详情',
      method: 'GET',
      path: (ctx) => `/system/social/client/${ctx.vars.id}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update',
      description: '修改社交客户端名称',
      method: 'PUT',
      path: '/system/social/client',
      body: (ctx) => ({
        id: ctx.vars.id,
        name: `${NAME}_updated`,
        type: TYPE,
        clientId: 'client-id',
        clientSecret: '******',
        authorizeUrl: 'https://example.com/oauth/authorize',
        tokenUrl: 'https://example.com/oauth/token',
        userInfoUrl: 'https://example.com/oauth/userinfo',
        scope: 'profile',
        openidField: 'id',
        nicknameField: 'name',
        avatarField: 'avatar',
        status: '1',
      }),
      response: { schema: ok() },
    },
    {
      id: 'delete',
      description: '删除社交客户端',
      method: 'DELETE',
      path: (ctx) => `/system/social/client/${ctx.vars.id}`,
      response: { schema: ok() },
    },
    {
      id: 'verify_deleted',
      description: '确认社交客户端已删除',
      method: 'GET',
      path: '/system/social/client/list',
      query: { pageNum: 1, pageSize: 10, name: NAME },
      response: { schema: pagedRow },
      after: (data) => {
        if ((data.rows as Array<{ name: string }>).some((item) => item.name.startsWith(NAME))) throw new Error(`删除后仍查到社交客户端 ${NAME}`)
      },
    },
  ],
})

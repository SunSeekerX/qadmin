import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, dataObj } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// nav CRUD 闭环：创建分类(返回含 id)→在分类下创建网站→更新→删除网站→删除分类
// create 返回 {data:{id,...}}，id 直接从响应取，无需反查
const CAT_NAME = `${TEST_PREFIX}cat`
const SITE_NAME = `${TEST_PREFIX}site`

export default defineLifecycle({
  module: 'biz.nav',
  steps: [
    {
      id: 'create_category',
      description: '创建分类',
      method: 'POST',
      path: '/nav/categories',
      body: { name: CAT_NAME, sort: 99 },
      response: { schema: dataObj(z.object({ id: z.number() }).passthrough()) },
      after: (data, ctx) => { ctx.vars.categoryId = data.id },
    },
    {
      id: 'create_website',
      description: '在分类下创建网站',
      method: 'POST',
      path: '/nav/websites',
      body: (ctx) => ({ name: SITE_NAME, url: 'https://example.com', categoryId: ctx.vars.categoryId, sort: 1 }),
      response: { schema: dataObj(z.object({ id: z.number() }).passthrough()) },
      after: (data, ctx) => { ctx.vars.websiteId = data.id },
    },
    {
      id: 'get_website',
      description: '获取网站详情',
      method: 'GET',
      path: (ctx) => `/nav/websites/${ctx.vars.websiteId}`,
      response: { schema: dataObj() },
    },
    {
      id: 'update_website',
      description: '更新网站名称',
      method: 'PUT',
      path: (ctx) => `/nav/websites/${ctx.vars.websiteId}`,
      body: (ctx) => ({ name: `${SITE_NAME}-改`, url: 'https://example.org', categoryId: ctx.vars.categoryId }),
      response: { schema: dataObj() },
    },
    {
      id: 'update_category',
      description: '更新分类名称',
      method: 'PUT',
      path: (ctx) => `/nav/categories/${ctx.vars.categoryId}`,
      body: { name: `${CAT_NAME}-改`, sort: 88 },
      response: { schema: dataObj() },
    },
    {
      id: 'delete_website',
      description: '删除网站',
      method: 'DELETE',
      path: (ctx) => `/nav/websites/${ctx.vars.websiteId}`,
      response: { schema: ok() },
    },
    {
      id: 'delete_category',
      description: '删除分类',
      method: 'DELETE',
      path: (ctx) => `/nav/categories/${ctx.vars.categoryId}`,
      response: { schema: ok() },
    },
  ],
  // 兜底：若中途失败，尽力删掉残留网站与分类
  cleanup: async (ctx) => {
    if (ctx.vars.websiteId) await ctx.del(`/nav/websites/${ctx.vars.websiteId}`).catch(() => {})
    if (ctx.vars.categoryId) await ctx.del(`/nav/categories/${ctx.vars.categoryId}`).catch(() => {})
  },
})

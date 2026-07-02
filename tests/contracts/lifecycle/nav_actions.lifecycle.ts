import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, dataObj } from '@/lib/schemas'

export default defineLifecycle({
  module: 'biz.nav.actions',
  steps: [
    {
      id: 'category_detail',
      description: '读取导航分类详情',
      method: 'GET',
      path: '/nav/categories/1',
      response: { schema: dataObj(z.object({ id: z.number(), name: z.string() }).passthrough()) },
    },
    {
      id: 'category_websites_paging',
      description: '分页读取分类下网站',
      method: 'GET',
      path: '/nav/categories/1/websites/paging',
      query: { pageNum: 1, pageSize: 10 },
      response: { schema: dataObj(z.object({ rows: z.array(z.any()), total: z.number() }).passthrough()) },
    },
    {
      id: 'bulk_delete_categories_missing',
      description: '批量删除不存在分类应保持成功返回',
      method: 'DELETE',
      path: '/nav/categories',
      body: [],
      response: { schema: ok() },
    },
    {
      id: 'bulk_delete_websites_missing',
      description: '批量删除不存在网站应保持成功返回',
      method: 'DELETE',
      path: '/nav/websites',
      body: [],
      response: { schema: ok() },
    },
  ],
})

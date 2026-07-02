import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { dataObj, unauthorized, validationError } from '@/lib/schemas'

// nav: /nav/data 公开；其余需鉴权。categories 分页返回 {data:{rows,total}} 嵌套
export default defineContract({
  module: 'biz.nav',
  endpoints: [
    {
      id: 'nav_data',
      method: 'GET',
      path: '/nav/data',
      description: '前端导航数据（公开，分类+网站聚合）',
      auth: 'none',
      response: { status: 200, schema: dataObj(z.array(z.any())) },
    },
    {
      id: 'categories_paging',
      method: 'GET',
      path: '/nav/categories',
      description: '分页查询分类',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: dataObj(z.object({ rows: z.array(z.any()), total: z.number() }).passthrough()) },
    },
    {
      id: 'websites',
      method: 'GET',
      path: '/nav/websites',
      description: '网站列表',
      auth: 'admin',
      response: { status: 200, schema: dataObj(z.array(z.any())) },
    },
    {
      id: 'categories_no_token',
      method: 'GET',
      path: '/nav/categories',
      description: '无 token 查询分类应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'create_category_validation',
      method: 'POST',
      path: '/nav/categories',
      description: '新增分类名称过短应校验失败(Length 2-50)',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'x' } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'create_website_validation',
      method: 'POST',
      path: '/nav/websites',
      description: '新增网站 url 非法应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'QA站点', url: 'not-a-url', categoryId: 1 } },
      response: { status: 400, schema: validationError() },
    },
  ],
})

import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, dataObj, unauthorized, validationError, bizError } from '@/lib/schemas'

const postRow = z.object({ postId: z.number(), postName: z.string() }).passthrough()

export default defineContract({
  module: 'base.post',
  endpoints: [
    {
      id: 'list_posts',
      method: 'GET',
      path: '/system/post/list',
      description: '分页查询岗位',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged(postRow) },
    },
    {
      id: 'list_posts_filter',
      method: 'GET',
      path: '/system/post/list',
      description: '按岗位名称筛选',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10, postName: '董事长' } },
      response: { status: 200, schema: paged(postRow) },
    },
    {
      id: 'get_post_by_id',
      method: 'GET',
      path: '/system/post/:postId',
      description: '按 ID 获取岗位（真实 id 自动解析）',
      auth: 'admin',
      response: { status: 200, schema: dataObj() },
    },

    // ===== 负向用例 =====
    {
      id: 'list_posts_no_token',
      method: 'GET',
      path: '/system/post/list',
      description: '无 token 查询岗位应鉴权失败(code=401)',
      auth: 'admin',
      expect: 'unauthorized',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'add_post_validation',
      method: 'POST',
      path: '/system/post',
      description: '新增岗位缺必填字段应校验失败(HTTP 400)',
      auth: 'admin',
      expect: 'validation',
      request: { body: { postName: '' } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'add_post_duplicate',
      method: 'POST',
      path: '/system/post',
      description: '新增重复岗位编码(ceo)应业务失败',
      auth: 'admin',
      expect: 'bizError',
      request: { body: { postCode: 'ceo', postName: 'dup', postSort: 99, status: '0' } },
      response: { status: 200, schema: bizError() },
    },
  ],
})

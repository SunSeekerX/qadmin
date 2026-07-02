import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, paged, bizError } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 写操作健壮性闭环：重复删、删后改、建后重建、超长字段写入截断
// 测试目标：验证后端对"不存在资源"和"边界操作"的健壮性，不崩溃
const CODE = `${TEST_PREFIX}robust`
const postRow = z.object({ postId: z.number(), postCode: z.string() }).passthrough()

export default defineLifecycle({
  module: 'boundary.robustness_actions',
  steps: [
    // ===== 1. 正常建一个岗位 =====
    {
      id: 'create_post',
      description: '新增岗位(健壮性用)',
      method: 'POST',
      path: '/system/post',
      body: { postCode: CODE, postName: 'QA健壮性岗位', postSort: 99, status: '0' },
      response: { schema: ok() },
    },
    {
      id: 'find_post_id',
      description: '反查新增岗位 id',
      method: 'GET',
      path: '/system/post/list',
      query: { pageNum: 1, pageSize: 10, postCode: CODE },
      response: { schema: paged(postRow) },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((r) => r.postCode === CODE)
        if (!row) throw new Error(`反查不到 ${CODE}`)
        ctx.vars.postId = row.postId
      },
    },

    // ===== 2. 重复创建同 code 应业务失败 =====
    {
      id: 'duplicate_create',
      description: '重复创建同 postCode 应业务失败',
      method: 'POST',
      path: '/system/post',
      body: { postCode: CODE, postName: 'QA重复岗位', postSort: 98, status: '0' },
      expect: 'bizError',
      response: { schema: bizError() },
    },

    // ===== 3. 正常删除 =====
    {
      id: 'delete_post',
      description: '删除岗位',
      method: 'DELETE',
      path: (ctx) => `/system/post/${ctx.vars.postId}`,
      response: { schema: ok() },
    },

    // ===== 4. 重复删同一个(已删) =====
    {
      id: 'double_delete',
      description: '再次删除已删岗位(幂等)应返回成功',
      method: 'DELETE',
      path: (ctx) => `/system/post/${ctx.vars.postId}`,
      response: { schema: ok() },
    },

    // ===== 5. 删后改(修改已删除的) 必须业务失败：删后还能改 = 错误行为 =====
    {
      id: 'update_after_delete',
      description: '修改已删除岗位应业务失败(资源不存在)，不得静默成功',
      method: 'PUT',
      path: '/system/post',
      body: (ctx) => ({ postId: ctx.vars.postId, postCode: CODE, postName: 'QA删后改', postSort: 77, status: '0' }),
      expect: 'bizError',
      response: { schema: bizError() },
    },

    // ===== 6. 删后查(查已删除的) 必须资源不存在：返回已删岗位对象 = 错误行为 =====
    {
      id: 'get_after_delete',
      description: '查询已删除岗位详情应返回空/null，不得返回已删资源',
      method: 'GET',
      path: (ctx) => `/system/post/${ctx.vars.postId}`,
      // 删后再读断言「资源不存在」：data 必须为 null 或缺省（NestJS 返回 null 时 AjaxResult 不带 data 键）；
      // 若返回岗位对象即「删除后仍能读」的错误行为，schema 校验失败 → 判失败
      response: { schema: z.object({ code: z.literal(200), data: z.null().optional() }).passthrough() },
    },

    // ===== 7. 删后重建同 code(应成功) =====
    {
      id: 'recreate_after_delete',
      description: '删除后重建同 postCode 应成功',
      method: 'POST',
      path: '/system/post',
      body: { postCode: CODE, postName: 'QA重建岗位', postSort: 96, status: '0' },
      response: { schema: ok() },
    },
    {
      id: 'find_recreated_id',
      description: '反查重建岗位 id',
      method: 'GET',
      path: '/system/post/list',
      query: { pageNum: 1, pageSize: 10, postCode: CODE },
      response: { schema: paged(postRow) },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((r) => r.postCode === CODE)
        if (!row) throw new Error(`重建后反查不到 ${CODE}`)
        ctx.vars.postId2 = row.postId
      },
    },
    {
      id: 'cleanup_recreated',
      description: '清理重建的岗位',
      method: 'DELETE',
      path: (ctx) => `/system/post/${ctx.vars.postId2}`,
      response: { schema: ok() },
    },
  ],
  cleanup: async (ctx) => {
    if (ctx.vars.postId) await ctx.del(`/system/post/${ctx.vars.postId}`).catch(() => {})
    if (ctx.vars.postId2) await ctx.del(`/system/post/${ctx.vars.postId2}`).catch(() => {})
  },
})

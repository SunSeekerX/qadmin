import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// RBAC 越权闭环：创建无菜单权限的角色+用户，登录该用户，
// 尝试访问 admin 专属的高权端点，断言 code !== 200（被权限拦截）。
// 安全要点：
//  - login_low_user 的 after 设 ctx.vars.lowTokenSet=true，后续越权步骤在 after 里
//    先检查此标记，未设则 throw（防止 login 失败后拿 admin token 假绿）
//  - 越权步骤的 response schema 接受任意 code，但 after 显式断言 code !== 200
//  - 写操作越权(create_user)用 TEST_PREFIX 构造 userName，cleanup 兜底删
const LOW_ROLE_KEY = `${TEST_PREFIX}rbac_low`
const LOW_ROLE_NAME = `${TEST_PREFIX}低权角色`
const LOW_USER = `${TEST_PREFIX}rbac_user`
const ESCALATION_USER = `${TEST_PREFIX}rbac_esc`

const assertBlocked = (data: any, stepId: string) => {
  if (!data || typeof data !== 'object') return
  if (data.code === 200) throw new Error(`[${stepId}] 低权用户应被拦截但 code=200，权限体系失效`)
}

const guardLowToken = (ctx: any, stepId: string) => {
  if (!ctx.vars.lowTokenSet) throw new Error(`[${stepId}] 低权 token 未获取成功，此步骤不可靠，中止`)
}

export default defineLifecycle({
  module: 'boundary.rbac',
  steps: [
    {
      id: 'create_low_role',
      description: '创建无菜单权限的低权角色',
      method: 'POST',
      path: '/system/role',
      body: { roleName: LOW_ROLE_NAME, roleKey: LOW_ROLE_KEY, roleSort: 99, status: '0', menuCheckStrictly: true, deptCheckStrictly: true, menuIds: [] },
      response: { schema: ok() },
    },
    {
      id: 'find_low_role_id',
      description: '反查低权角色 id',
      method: 'GET',
      path: '/system/role/list',
      query: { pageNum: 1, pageSize: 10, roleName: LOW_ROLE_NAME },
      response: { schema: z.object({ code: z.literal(200), data: z.object({ rows: z.array(z.any()), total: z.number() }).passthrough() }).passthrough() },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((r) => r.roleKey === LOW_ROLE_KEY)
        if (!row) throw new Error(`反查不到低权角色 ${LOW_ROLE_KEY}`)
        ctx.vars.lowRoleId = row.roleId
      },
    },
    {
      id: 'create_low_user',
      description: '创建低权用户并绑定低权角色',
      method: 'POST',
      path: '/system/user',
      body: (ctx) => ({ userName: LOW_USER, nickName: '低权用户', password: 'Test123456', status: '0', postIds: [], roleIds: [ctx.vars.lowRoleId] }),
      response: { schema: ok() },
    },
    {
      id: 'find_low_user_id',
      description: '反查低权用户 id',
      method: 'GET',
      path: '/system/user/list',
      query: { pageNum: 1, pageSize: 10, userName: LOW_USER },
      response: { schema: z.object({ code: z.literal(200), data: z.object({ rows: z.array(z.any()), total: z.number() }).passthrough() }).passthrough() },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((r) => r.userName === LOW_USER)
        if (!row) throw new Error(`反查不到低权用户 ${LOW_USER}`)
        ctx.vars.lowUserId = row.userId
      },
    },
    {
      id: 'login_low_user',
      description: '以低权用户登录，切换 token',
      method: 'GET',
      path: '/getInfo',
      response: { schema: z.object({ code: z.literal(200) }).passthrough() },
      after: async (_data, ctx) => {
        ctx.vars.adminToken = ctx.token
        const lowToken = await ctx.login(LOW_USER, 'Test123456')
        if (!lowToken) throw new Error('低权用户登录失败，无法进行越权测试')
        ctx.token = lowToken
        ctx.vars.lowTokenSet = true
      },
    },
    {
      id: 'low_user_getinfo',
      description: '低权用户可获取自身信息(验证 token 有效)',
      method: 'GET',
      path: '/getInfo',
      response: { schema: z.object({ code: z.literal(200), data: z.object({ permissions: z.array(z.string()), roles: z.array(z.string()) }).passthrough() }).passthrough() },
      after: (data, ctx) => {
        guardLowToken(ctx, 'low_user_getinfo')
        const perms = data.permissions as string[]
        if (perms.includes('*:*:*')) throw new Error('低权用户不应有 *:*:* 全权限')
      },
    },
    {
      id: 'low_user_try_user_list',
      description: '低权用户查用户列表应被权限拦截(code!=200)',
      method: 'GET',
      path: '/system/user/list',
      query: { pageNum: 1, pageSize: 10 },
      response: { schema: z.object({ code: z.number() }).passthrough() },
      after: (data, ctx) => { guardLowToken(ctx, 'try_user_list'); assertBlocked(data, 'try_user_list') },
    },
    {
      id: 'low_user_try_role_list',
      description: '低权用户查角色列表应被权限拦截',
      method: 'GET',
      path: '/system/role/list',
      query: { pageNum: 1, pageSize: 10 },
      response: { schema: z.object({ code: z.number() }).passthrough() },
      after: (data, ctx) => { guardLowToken(ctx, 'try_role_list'); assertBlocked(data, 'try_role_list') },
    },
    {
      id: 'low_user_try_config_list',
      description: '低权用户查系统配置应被权限拦截',
      method: 'GET',
      path: '/system/config/list',
      query: { pageNum: 1, pageSize: 10 },
      response: { schema: z.object({ code: z.number() }).passthrough() },
      after: (data, ctx) => { guardLowToken(ctx, 'try_config_list'); assertBlocked(data, 'try_config_list') },
    },
    {
      id: 'low_user_try_monitor_dashboard',
      description: '低权用户访问监控仪表盘应被权限拦截',
      method: 'GET',
      path: '/monitor/dashboard',
      response: { schema: z.object({ code: z.number() }).passthrough() },
      after: (data, ctx) => { guardLowToken(ctx, 'try_monitor'); assertBlocked(data, 'try_monitor') },
    },
    {
      id: 'low_user_try_create_user',
      description: '低权用户创建用户应被权限拦截',
      method: 'POST',
      path: '/system/user',
      body: { userName: ESCALATION_USER, nickName: 'hack', password: 'Test123456', status: '0', postIds: [], roleIds: [] },
      response: { schema: z.object({ code: z.number() }).passthrough() },
      after: (data, ctx) => { guardLowToken(ctx, 'try_create_user'); assertBlocked(data, 'try_create_user') },
    },
    {
      id: 'low_user_try_delete_admin',
      description: '低权用户删除 admin(userId=1)应被拦截',
      method: 'DELETE',
      path: '/system/user/1',
      response: { schema: z.object({ code: z.number() }).passthrough() },
      after: (data, ctx) => { guardLowToken(ctx, 'try_delete_admin'); assertBlocked(data, 'try_delete_admin') },
    },
    {
      id: 'low_user_try_online_list',
      description: '低权用户查在线用户应被拦截',
      method: 'GET',
      path: '/monitor/online/list',
      query: { pageNum: 1, pageSize: 10 },
      response: { schema: z.object({ code: z.number() }).passthrough() },
      after: (data, ctx) => { guardLowToken(ctx, 'try_online_list'); assertBlocked(data, 'try_online_list') },
    },
    {
      id: 'low_user_try_cache_clear',
      description: '低权用户清缓存应被拦截',
      method: 'DELETE',
      path: '/monitor/cache/clearCacheAll',
      response: { schema: z.object({ code: z.number() }).passthrough() },
      after: (data, ctx) => { guardLowToken(ctx, 'try_cache_clear'); assertBlocked(data, 'try_cache_clear') },
    },
    {
      id: 'restore_admin',
      description: '切回 admin token',
      method: 'GET',
      path: '/getInfo',
      response: { schema: z.object({ code: z.number() }).passthrough() },
      after: async (_data, ctx) => {
        ctx.token = ctx.vars.adminToken || await ctx.login()
      },
    },
    {
      id: 'delete_low_user',
      description: '删除低权用户',
      method: 'DELETE',
      path: (ctx) => `/system/user/${ctx.vars.lowUserId}`,
      response: { schema: ok() },
    },
    {
      id: 'delete_low_role',
      description: '删除低权角色',
      method: 'DELETE',
      path: (ctx) => `/system/role/${ctx.vars.lowRoleId}`,
      response: { schema: ok() },
    },
  ],
  cleanup: async (ctx) => {
    // 恢复 admin token（login 失败时 ctx.token 可能仍是 admin 或已失效）
    if (ctx.vars.adminToken) ctx.token = ctx.vars.adminToken
    else ctx.token = await ctx.login().catch(() => ctx.token)
    // 删低权用户和角色
    if (ctx.vars.lowUserId) await ctx.del(`/system/user/${ctx.vars.lowUserId}`).catch(() => {})
    if (ctx.vars.lowRoleId) await ctx.del(`/system/role/${ctx.vars.lowRoleId}`).catch(() => {})
    // 兜底：如果越权创建用户竟然成功了（权限体系有洞），按 TEST_PREFIX 用户名找回并删掉
    const escList = await ctx.get('/system/user/list', { pageNum: 1, pageSize: 10, userName: ESCALATION_USER }).catch(() => null)
    const escRow = (escList?.data?.rows as any[] || []).find((r) => r.userName === ESCALATION_USER)
    if (escRow?.userId) await ctx.del(`/system/user/${escRow.userId}`).catch(() => {})
  },
})

import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

// 破坏性/重负载操作真实执行（用户确认 2026-06-19「真实执行」）
// 安全前提：影响的都是可重建/可重登数据——
//  - 日志清空：operlog/logininfor/jobLog 属审计日志，清空不影响业务
//  - 缓存清理：clearCacheAll 会清登录态(admin:*:token)，故放最后并随即重登验证恢复
//  - 强退：建一个独立 victim 用户、用它登录造真实会话，admin【始终用原始 token、全程不重登】
//          凭 victim 的完整 tokenId 强退它。两条断言确保强退真实生效：
//          ①victim 的 tokenId 从在线列表消失 ②用 victim token 再请求返回 code=401。
//          【为什么不重登 admin】：单会话模式下重登 admin 自身会 clearUserOnlineSessions+覆盖 token，
//          那样即便 deletOnline 没生效，断言也会假成立；且会踢掉共享环境里别的 admin 会话。
//          用独立 victim 则强退只动 victim，admin 会话不受任何影响（已 curl 验证）。
//  - diag-key 重置：仅诊断密钥，无业务影响
// 设计要点：
//  - online/list 直接扫 Redis（非 data-scope 过滤），稳定列出 victim 的完整 tokenId
//  - victim 的 userId 用它自己的 /system/user/profile 拿（user/list 带 @DataScope 对 admin 返回空，不可靠）
//  - victim 固定 userName：后端用户删除是软删(delFlag='2')，重名校验只看 delFlag='0'，
//    故软删后同名可再建，固定名可安全重跑。每跑一次会在 user 表留 1 行软删记录（后端软删行为，
//    测试无法消除，dev 库可接受）；用固定名而非时间戳后缀，避免失败时留下找不回的孤儿用户。
const VICTIM = `${TEST_PREFIX}logout`
const onlinePaged = z.object({ code: z.literal(200), data: z.object({ rows: z.array(z.object({ userName: z.string(), tokenId: z.string() }).passthrough()) }).passthrough() }).passthrough()

export default defineLifecycle({
  module: 'monitor.destructive',
  steps: [
    {
      id: 'clean_operlog',
      description: '清空操作日志并验证清空生效（清前有数据→清后大幅下降且≤1，clean 自身会回写1条）',
      method: 'GET',
      path: '/monitor/operlog/list',
      query: { pageNum: 1, pageSize: 1 },
      response: { schema: z.object({ code: z.literal(200), data: z.object({ total: z.number() }).passthrough() }).passthrough() },
      after: async (data, ctx) => {
        // 操作日志由带 @Log 装饰器的接口产生；本测试此前的强退/重置等写操作已写入若干条
        const before = data.total as number
        if (before <= 0) throw new Error('清空前操作日志为空，无法验证"清空"真实发生')
        const res = await ctx.del('/monitor/operlog/clean')
        if (res.code !== 200) throw new Error(`清空操作日志失败: ${JSON.stringify(res)}`)
        // 注意：clean 接口自身带 @Log，清表后会异步回写 1 条"清空日志"操作记录，
        // 故清后 total 不会是 0 而是 ≤1；断言"大幅下降且 ≤1"即可证明真清了表（而非 no-op）
        const after = await ctx.get('/monitor/operlog/list', { pageNum: 1, pageSize: 1 })
        const left = after.data.total as number
        if (left >= before || left > 1) throw new Error(`操作日志未真正清空: 清前 ${before} 清后 ${left}`)
      },
    },
    {
      id: 'clean_logininfor',
      description: '清空登录日志并验证清空生效（清前有数据→清后 total=0）',
      method: 'GET',
      path: '/monitor/logininfor/list',
      query: { pageNum: 1, pageSize: 1 },
      response: { schema: z.object({ code: z.literal(200), data: z.object({ total: z.number() }).passthrough() }).passthrough() },
      after: async (data, ctx) => {
        // 登录日志由每次登录写入；本测试运行至此已多次登录，必有数据
        if ((data.total as number) <= 0) throw new Error('清空前登录日志为空，无法验证"清空"真实发生')
        const res = await ctx.del('/monitor/logininfor/clean')
        if (res.code !== 200) throw new Error(`清空登录日志失败: ${JSON.stringify(res)}`)
        const after = await ctx.get('/monitor/logininfor/list', { pageNum: 1, pageSize: 1 })
        if ((after.data.total as number) !== 0) throw new Error(`清空后登录日志 total=${after.data.total}，未真正清空`)
      },
    },
    {
      id: 'clean_joblog',
      description: '清空任务日志并验证清空生效（先触发一次任务产生日志→清前有数据→清后 total=0）',
      method: 'GET',
      path: '/monitor/job/list',
      query: { pageNum: 1, pageSize: 1 },
      response: { schema: z.object({ code: z.literal(200) }).passthrough() },
      after: async (_data, ctx) => {
        // 任务日志依赖任务执行；dev 库本就 0 条。先手动触发种子任务(jobId=1)跑一次产生日志，
        // 才能验证"清空"真实发生（demo handler sleep 10s，job/run 同步阻塞约 10s，故步骤耗时较长）
        const run = await ctx.put('/monitor/job/run', { jobId: 1, jobGroup: 'DEFAULT' })
        if (run.code !== 200) throw new Error(`触发任务失败，无法造 jobLog: ${JSON.stringify(run)}`)
        const before = await ctx.get('/monitor/jobLog/list', { pageNum: 1, pageSize: 1 })
        if ((before.data.total as number) <= 0) throw new Error('触发任务后仍无 jobLog，无法验证"清空"真实发生')
        const res = await ctx.del('/monitor/jobLog/clean')
        if (res.code !== 200) throw new Error(`清空任务日志失败: ${JSON.stringify(res)}`)
        const after = await ctx.get('/monitor/jobLog/list', { pageNum: 1, pageSize: 1 })
        if ((after.data.total as number) !== 0) throw new Error(`清空后任务日志 total=${after.data.total}，未真正清空`)
      },
    },
    {
      id: 'regenerate_diag_key',
      description: '重置诊断密钥并验证本次调用真生效（记录旧 key→重置后必须变化且落库）',
      method: 'GET',
      path: '/monitor/diagnostics/diag-key',
      response: { schema: z.object({ code: z.literal(200) }).passthrough() },
      after: async (data, ctx) => {
        // 先记录重置前的旧 key（可能为 null，首次未生成）
        const oldKey = data.key ?? null
        // 执行本次重置
        const res = await ctx.post('/monitor/diagnostics/diag-key/regenerate')
        if (!res.data?.key) throw new Error(`重置未返回 key: ${JSON.stringify(res)}`)
        // 断言①：返回的新 key 必须不同于旧 key（证明本次 regenerate 真生效，而非返回旧值的 no-op）
        if (res.data.key === oldKey) throw new Error(`重置后 key 未变化（仍为旧值），本次 regenerate 未生效`)
        // 断言②：新 key 已落库（GET 读回应等于它）
        const readBack = await ctx.get('/monitor/diagnostics/diag-key')
        if (readBack.data?.key !== res.data.key) throw new Error(`重置后读回 key 不一致: 返回 ${res.data.key} 读回 ${readBack.data?.key}`)
      },
    },
    {
      id: 'force_logout',
      description: '强退独立 victim 会话：admin 不重登，断言 victim 下线且 token 失效（真实执行，不允许空过）',
      method: 'POST',
      path: '/system/user',
      // 建 victim 用户（admin 当前 token 发，body 函数无关 ctx）
      body: { userName: VICTIM, nickName: 'QA强退', password: 'Test123456', status: '0', postIds: [], roleIds: [] },
      response: { schema: ok() },
      after: async (_data, ctx) => {
        // 先拍一张登录前快照：若 cleanup 旧实现遗留了同名在线会话，只能用"登录前没有 / 登录后新增"来精确锁定本次 victim 会话
        const beforeLogin = await ctx.get('/monitor/online/list', { pageNum: 1, pageSize: 100 })
        const existingTokenIds = new Set(
          ((beforeLogin.data?.rows as any[]) || [])
            .filter((row) => row.userName === VICTIM)
            .map((row) => row.tokenId),
        )
        // victim 登录造一条真实在线会话（独立 token，绝不动 admin 的 ctx.token）
        const victimToken = await ctx.login(VICTIM, 'Test123456')
        // victim 自查 userId（user/list 受 @DataScope 影响对 admin 返回空，故用 profile）
        const profile = await ctx.probe('/system/user/profile', victimToken)
        ctx.vars.victimUserId = profile.data?.data?.user?.userId ?? profile.data?.data?.userId
        if (!ctx.vars.victimUserId) throw new Error(`victim 自查 userId 失败: ${JSON.stringify(profile.data).slice(0, 120)}`)
        // admin 用原始 token 查在线列表，只取"本次登录新增"的那条 victim 会话，避免误踢 cleanup 遗留的旧同名会话
        const afterLogin = await ctx.get('/monitor/online/list', { pageNum: 1, pageSize: 100 })
        const createdRows = ((afterLogin.data?.rows as any[]) || []).filter(
          (row) => row.userName === VICTIM && !existingTokenIds.has(row.tokenId),
        )
        if (createdRows.length !== 1) {
          throw new Error(`无法唯一锁定本次 victim 会话，新增匹配数=${createdRows.length}`)
        }
        const target = createdRows[0]
        // deletOnline 服务用 redis.get(tokenKey)，必须传完整 key（tokenId 字段，非 sessionId）
        const res = await ctx.del(`/monitor/online/${encodeURIComponent(target.tokenId)}`)
        if (res.code !== 200) throw new Error(`强退请求失败: ${JSON.stringify(res)}`)
        // 断言①：victim 的 tokenId 已从在线列表消失（admin 仍用原始 token 查）
        const after = await ctx.get('/monitor/online/list', { pageNum: 1, pageSize: 100 })
        if ((after.data?.rows as any[])?.some((r) => r.tokenId === target.tokenId)) {
          throw new Error(`强退后 tokenId ${target.tokenId} 仍在线，强退未生效`)
        }
        // 断言②：用被强退的 victimToken 再请求应失效（HTTP 200 + code=401）
        const probe = await ctx.probe('/system/user/profile', victimToken)
        if (probe.data?.code !== 401) {
          throw new Error(`被强退 token 仍有效，期望 code=401 实际 ${JSON.stringify(probe.data).slice(0, 120)}`)
        }
      },
    },
    {
      id: 'clear_cache_all',
      description: '清空全部缓存并验证缓存真被清（清前 qadmin:sys:dict 有键→清后无键）；随后重登验证登录态自愈',
      method: 'GET',
      path: '/monitor/cache/getKeys/qadmin:sys:dict',
      response: { schema: z.record(z.string(), z.any()) },
      after: async (_data, ctx) => {
        // 先读一次内置字典，确保 qadmin:sys:dict 缓存被填充
        await ctx.get('/system/dict/data/type/sys_normal_disable')
        const before = await ctx.get('/monitor/cache/getKeys/qadmin:sys:dict')
        const beforeKeys = Array.isArray(before.data) ? before.data : []
        if (beforeKeys.length === 0) throw new Error('清空前 qadmin:sys:dict 缓存为空，无法验证"清缓存"真实发生')
        // 真正清空（会一并清掉 qadmin:admin:token 登录态）
        const res = await ctx.del('/monitor/cache/clearCacheAll')
        if (res.code !== 200) throw new Error(`清空缓存失败: ${JSON.stringify(res)}`)
        // 登录态已被清，重登刷新 ctx.token 再查
        ctx.token = await ctx.login()
        const after = await ctx.get('/monitor/cache/getKeys/qadmin:sys:dict')
        const afterKeys = Array.isArray(after.data) ? after.data : []
        if (afterKeys.length !== 0) throw new Error(`清缓存后 qadmin:sys:dict 仍有键 ${JSON.stringify(afterKeys)}，未真正清空`)
      },
    },
    {
      id: 'verify_relogin',
      description: '清缓存后重登并验证可正常访问（登录态自愈）',
      method: 'GET',
      path: '/monitor/cache/getNames',
      response: { schema: z.union([z.array(z.any()), z.record(z.string(), z.any())]) },
    },
  ],
  // 兜底清理 victim 用户。不依赖 ctx.vars.victimUserId（它要到 victim 登录后才写入，
  // 若主流程在"创建成功→写入 userId"之间任何一步失败就拿不到），改为按确定凭据独立找回：
  // 用 victim 凭据登录 → profile 拿自身 userId → admin 清所有同名在线会话 → admin 软删用户。
  // 这样既能处理"创建成功但主流程中途失败"的残留，也不会因 cleanup 自己的 victim 登录再留下脏在线会话。
  cleanup: async (ctx) => {
    try {
      const victimToken = await ctx.login(VICTIM, 'Test123456').catch(() => null)
      let userId: number | undefined
      if (victimToken) {
        const profile = await ctx.probe('/system/user/profile', victimToken)
        userId = profile.data?.data?.user?.userId ?? profile.data?.data?.userId
      }
      // clear_cache_all 成功但后续步骤失败时，ctx.token 可能已失效；cleanup 自恢复 admin 登录态后再做清理
      ctx.token = await ctx.login().catch(() => ctx.token)
      const list = await ctx.get('/monitor/online/list', { pageNum: 1, pageSize: 100 }).catch(() => null)
      const tokenIds = ((list?.data?.rows as any[]) || [])
        .filter((row) => row.userName === VICTIM)
        .map((row) => row.tokenId)
      for (const tokenId of tokenIds) {
        await ctx.del(`/monitor/online/${encodeURIComponent(tokenId)}`).catch((e) => console.error('[cleanup] 踢 victim 会话失败', e))
      }
      if (userId) await ctx.del(`/system/user/${userId}`).catch((e) => console.error('[cleanup] 删 victim 失败', e))
    } catch (e) {
      console.error('[cleanup] victim 清理异常', e)
    }
  },
})

import { describe, it, beforeAll, afterAll, expect } from 'vitest'

import { HttpClient } from '@/lib/http_client'
import { env } from '@/lib/env'
import { getRedis, closeRedis } from '@/lib/redis'
import { initAuth, getTokenForAuth, loginAs } from '@/lib/auth'
import { validateResponse } from '@/lib/validator'
import type { AuthTokens } from '@/lib/auth'
import type { Lifecycle, LifecycleCtx, LifecycleStep, ExpectKind } from '@/lib/types'

// CRUD 闭环运行器：按序执行 create→get→update→delete，步骤间共享 ctx.vars。
// 数据按端加前缀(TEST_PREFIX=qa_test_<后端>_)，残留可归因到后端；前缀只隔离新建行，含改共享单例的套件须单后端串行（见 CLAUDE.md）。
//  - 步骤 HTTP 404/501 → 判失败：8 后端均承诺全量对齐 NestJS 且可运行，缺写接口是同构缺口必须暴露（见根 CLAUDE.md [人工决策-2026-06-19 14:02:41]），不再静默 skip
//  - 步骤间任一断言失败 → 该组失败，但 afterAll 仍兜底 cleanup（避免脏数据残留）
//  - 步骤顺序强相关：前置步骤失败时置 aborted，后续依赖步骤一并 skip（避免单个根因炸出一串级联失败噪音）

const resolve = <T>(v: T | ((ctx: LifecycleCtx) => T), ctx: LifecycleCtx): T =>
  typeof v === 'function' ? (v as (ctx: LifecycleCtx) => T)(ctx) : v

// 与 contract_runner 同口径：按 expect 切换断言（这里步骤默认 success）
const assertStep = (res: { status: number; data: any }, step: LifecycleStep, expectKind: ExpectKind) => {
  if (expectKind === 'validation') {
    expect(res.status, `[${step.id}] 期望校验失败 HTTP 400，实际 ${res.status}`).toBe(400)
  } else if (expectKind === 'unauthorized' || expectKind === 'bizError') {
    expect(res.status, `[${step.id}] 期望 HTTP 200(异常在 body)，实际 ${res.status}`).toBe(200)
  } else {
    expect(res.status, `[${step.id}] 返回 HTTP ${res.status}`).toBeGreaterThanOrEqual(200)
    expect(res.status, `[${step.id}] 返回 HTTP ${res.status}`).toBeLessThan(300)
  }
  const result = validateResponse(res.data, step.response.schema)
  if (result.success === false) console.error(`[${step.id}] 结构校验失败:\n`, result.error, '\n实际:', JSON.stringify(res.data).slice(0, 500))
  expect(result.success, `[${step.id}] 响应结构不符`).toBe(true)
}

export const runLifecycle = (lifecycle: Lifecycle) => {
  describe(`${lifecycle.module} (lifecycle)`, () => {
    let client: HttpClient
    let tokens: AuthTokens
    let ctx: LifecycleCtx
    let aborted = false // 前置步骤未实现/失败 → 后续步骤连带 skip

    beforeAll(async () => {
      client = new HttpClient()
      const redis = getRedis()
      await redis.connect().catch(() => {})
      tokens = await initAuth(client)
      const token = getTokenForAuth(tokens, 'admin')
      // helper 每次都读 ctx.token（不闭包旧值），故重登后 ctx.token = await ctx.login() 能即时生效
      ctx = {
        vars: {},
        token,
        get: async (path, query) => (await client.get(path, query, ctx.token)).data,
        del: async (path) => (await client.request({ method: 'DELETE', path, token: ctx.token })).data,
        post: async (path, body) => (await client.request({ method: 'POST', path, body, token: ctx.token })).data,
        put: async (path, body) => (await client.request({ method: 'PUT', path, body, token: ctx.token })).data,
        request: async (options) => {
          const res = await client.request({ ...options, token: ctx.token })
          return { status: res.status, data: res.data }
        },
        login: async (username, password) =>
          username && password ? loginAs(client, username, password) : loginAs(client, env.ADMIN_USERNAME, env.ADMIN_PASSWORD),
        probe: async (path, token, query) => {
          const r = await client.get(path, query, token)
          return { status: r.status, data: r.data }
        },
      }
    })

    afterAll(async () => {
      // 兜底清理：即便中途失败也尝试删 qa_test_ 残留
      if (lifecycle.cleanup) await lifecycle.cleanup(ctx).catch((e) => console.error('[cleanup]', e))
      await closeRedis()
    })

    for (const step of lifecycle.steps) {
      it(`[${step.id}] ${step.description}`, async (testCtx) => {
        if (aborted) { testCtx.skip(); return }
        if (!ctx.token) { testCtx.skip(); return }

        const path = resolve(step.path, ctx)
        const body = step.body ? resolve(step.body, ctx) : undefined
        const query = step.query ? resolve(step.query, ctx) : undefined
        const rawBody = step.rawBody ? resolve(step.rawBody, ctx) : undefined
        const res = await client.request({ method: step.method, path, query, body, rawBody, token: ctx.token })

        // 写接口缺失/未实现（404/501）→ 判失败：8 后端均承诺全量对齐 NestJS 且可运行，
        // 缺写接口是同构缺口必须暴露（根 CLAUDE.md [人工决策-2026-06-19 14:02:41]），不再静默 skip。
        // 先置 aborted 让后续依赖步骤连带 skip，避免单个根因炸出一串级联失败噪音。
        if (res.status === 404 || res.status === 501) {
          aborted = true
          throw new Error(`[${step.id}] 写接口返回 HTTP ${res.status}：被承诺对齐 NestJS 的后端不应缺该接口（同构缺口判失败，不再静默 skip）`)
        }

        assertStep(res, step, step.expect ?? 'success')
        if (step.after) await step.after(res.data?.data ?? res.data, ctx)
      })
    }
  })
}

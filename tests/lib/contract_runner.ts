import { describe, it, expect, beforeAll, afterAll } from 'vitest'

import { env } from '@/lib/env'
import { HttpClient } from '@/lib/http_client'
import { getRedis, closeRedis } from '@/lib/redis'
import { initAuth, getTokenForAuth } from '@/lib/auth'
import { validateResponse } from '@/lib/validator'
import { createIdResolver } from '@/lib/fixtures'
import type { AuthTokens } from '@/lib/auth'
import type { Contract, ApiEndpoint } from '@/lib/types'
import type { ResolverAuth } from '@/lib/fixtures'

// 单后端 case 运行器：对 contract 里每个 active(非 skip) 端点，
// 解析路径参数后请求，按 ep.expect 切换断言口径：
//  - success(默认)    → HTTP 2xx + schema 通过；4xx/5xx 视为 fail
//  - unauthorized     → 故意不带 token，断言 HTTP 200 + code=401
//  - validation       → HTTP 400 + code=400 + errCode=VALIDATION_FAILED
//  - bizError         → HTTP 200 + code 非 200
//  - 凭证缺失 / 路径参数解析不到真实 id → 显式 skip（不静默放过）
//  - coverage_gate：整组全 skip → fail，避免"假绿"

const TEMPLATE: Record<string, () => string> = {
  '{{ADMIN_USERNAME}}': () => env.ADMIN_USERNAME,
  '{{ADMIN_PASSWORD}}': () => env.ADMIN_PASSWORD,
}

const resolveTpl = (v: unknown): unknown => {
  if (typeof v === 'string') return TEMPLATE[v] ? TEMPLATE[v]() : v
  if (Array.isArray(v)) return v.map(resolveTpl)
  if (v && typeof v === 'object') return Object.fromEntries(Object.entries(v).map(([k, x]) => [k, resolveTpl(x)]))
  return v
}

// success 断言：HTTP 2xx + schema
const assertSuccess = (res: { status: number; data: any }, ep: ApiEndpoint) => {
  expect(res.status, `${ep.method} ${ep.path} 返回 HTTP ${res.status}`).toBeGreaterThanOrEqual(200)
  expect(res.status, `${ep.method} ${ep.path} 返回 HTTP ${res.status}`).toBeLessThan(300)
  const result = validateResponse(res.data, ep.response.schema)
  if (result.success === false) console.error(`[${ep.id}] 数据结构校验失败:\n`, result.error, '\n实际:', JSON.stringify(res.data).slice(0, 500))
  expect(result.success, `[${ep.id}] 数据结构不符`).toBe(true)
}

// validation 断言：HTTP 400 + schema(code=400/errCode)
const assertValidation = (res: { status: number; data: any }, ep: ApiEndpoint) => {
  expect(res.status, `${ep.method} ${ep.path} 期望校验失败 HTTP 400，实际 ${res.status}`).toBe(400)
  const result = validateResponse(res.data, ep.response.schema)
  if (result.success === false) console.error(`[${ep.id}] 校验失败响应不符:\n`, result.error, '\n实际:', JSON.stringify(res.data).slice(0, 500))
  expect(result.success, `[${ep.id}] 校验失败响应结构不符`).toBe(true)
}

// notFound 断言：HTTP 404 + schema(code=404)
const assertNotFound = (res: { status: number; data: any }, ep: ApiEndpoint) => {
  expect(res.status, `${ep.method} ${ep.path} 期望 HTTP 404，实际 ${res.status}`).toBe(404)
  const result = validateResponse(res.data, ep.response.schema)
  if (result.success === false) console.error(`[${ep.id}] 404 响应不符:\n`, result.error, '\n实际:', JSON.stringify(res.data).slice(0, 500))
  expect(result.success, `[${ep.id}] 404 响应结构不符`).toBe(true)
}

// forbidden 断言：HTTP 403 + schema(code=403/errCode)（安全拒绝：越权/租户不存在/缓存白名单）
const assertForbidden = (res: { status: number; data: any }, ep: ApiEndpoint) => {
  expect(res.status, `${ep.method} ${ep.path} 期望 HTTP 403，实际 ${res.status}`).toBe(403)
  const result = validateResponse(res.data, ep.response.schema)
  if (result.success === false) console.error(`[${ep.id}] 403 响应不符:\n`, result.error, '\n实际:', JSON.stringify(res.data).slice(0, 500))
  expect(result.success, `[${ep.id}] 403 响应结构不符`).toBe(true)
}

// unauthorized / bizError 断言：HTTP 200 + schema(code 非 200)
const assertBodyError = (res: { status: number; data: any }, ep: ApiEndpoint) => {
  expect(res.status, `${ep.method} ${ep.path} 期望 HTTP 200(业务异常在 body)，实际 ${res.status}`).toBe(200)
  const result = validateResponse(res.data, ep.response.schema)
  if (result.success === false) console.error(`[${ep.id}] 异常响应不符:\n`, result.error, '\n实际:', JSON.stringify(res.data).slice(0, 500))
  expect(result.success, `[${ep.id}] 异常响应结构不符`).toBe(true)
}

const assertByExpect = (res: { status: number; data: any }, ep: ApiEndpoint) => {
  switch (ep.expect ?? 'success') {
    case 'validation': return assertValidation(res, ep)
    case 'notFound': return assertNotFound(res, ep)
    case 'forbidden': return assertForbidden(res, ep)
    case 'unauthorized':
    case 'bizError': return assertBodyError(res, ep)
    default: return assertSuccess(res, ep)
  }
}

export const runContractCases = (contract: Contract) => {
  describe(contract.module, () => {
    let client: HttpClient
    let tokens: AuthTokens
    let resolver: ReturnType<typeof createIdResolver>
    let verified = 0

    beforeAll(async () => {
      client = new HttpClient()
      const redis = getRedis()
      await redis.connect().catch(() => {})
      tokens = await initAuth(client)
      const getJson = async (path: string, authType: ResolverAuth, query?: Record<string, any>) => {
        const token = authType === 'none' ? undefined : getTokenForAuth(tokens, authType)
        const res = await client.get(path, query, token)
        return res.data
      }
      resolver = createIdResolver(getJson)
    })

    afterAll(async () => {
      await closeRedis()
    })

    const active = contract.endpoints.filter((e) => !e.tags?.includes('skip'))

    for (const ep of active) {
      it(`[${ep.id}] ${ep.description}`, async (ctx) => {
        const expectKind = ep.expect ?? 'success'
        // unauthorized 用例：故意不带 token，验证守卫拦截；其余按 auth 取 token
        const useToken = expectKind !== 'unauthorized' && ep.auth !== 'none'
        const token = useToken ? getTokenForAuth(tokens, ep.auth) : undefined
        if (useToken && !token) { ctx.skip(); return }

        let path = ep.path
        if (/:(\w+)/.test(path)) {
          const r = await resolver.resolveParams(path)
          if (r.status !== 'real') { ctx.skip(); return }
          path = path.replace(/:(\w+)/g, (_, p) => r.params[p])
        }

        const query = resolveTpl(ep.request?.query) as Record<string, any> | undefined
        const body = resolveTpl(ep.request?.body)
        const headers = ep.request?.headers
        const res = await client.request({ method: ep.method, path, query, body, token, headers })

        assertByExpect(res, ep)
        verified++
      })
    }

    if (active.length > 0) {
      it('[coverage_gate] 至少一个端点被真正验证（防全 skip 假绿）', () => {
        expect(verified, `${contract.module}: ${active.length} 个 active 端点无一通过（凭证未配/库内无数据/后端未起？）`).toBeGreaterThan(0)
      })
    }
  })
}

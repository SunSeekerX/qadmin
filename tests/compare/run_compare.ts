import { env } from '@/lib/env'
import { BROWSER_UA } from '@/lib/http_client'
import { createIdResolver, type ResolverAuth } from '@/lib/fixtures'
import type { ApiEndpoint } from '@/lib/types'

import { ALL_CONTRACTS } from '@/contracts/registry'
import * as core from './compare_core'

// 跨后端一致性对比，两遍：
//  ① 只读成功端点(含 biz)：比响应「字段存在性 + 值类型」(diffStructures)，规避跨语言序列化噪音
//  ② 负向端点：同一非法输入打三端，比错误契约 HTTP状态码 + body.code + errCode（i18n 跨后端契约），不比 msg
// 契约来源 contracts/registry，与单后端 cases 同一份，加契约两边自动同步。

interface TargetResp { status: number; data: any; durationMs: number; error?: string }
interface CompareResult {
  id: string; module: string; description: string
  statuses: Record<string, number>
  diffs: core.FieldDiff[]
  verdict: 'match' | 'diff' | 'status_mismatch' | 'consistent_reject' | 'skipped' | 'insufficient'
  durations: Record<string, number>
}
// 负向错误契约：{status, code, errCode} 三元组，三端应逐字一致
interface ErrShape { status: number; code: any; errCode: any }
interface NegResult {
  id: string; module: string; description: string
  shapes: Record<string, ErrShape>
  verdict: 'match' | 'mismatch' | 'skipped' | 'insufficient'
}

const callTarget = async (target: core.BackendTarget, ep: ApiEndpoint, path: string, token: string): Promise<TargetResp> => {
  const url = new URL(`${target.baseUrl}${target.apiPrefix}${path}`)
  if (ep.request?.query) for (const [k, v] of Object.entries(ep.request.query)) if (v != null) url.searchParams.set(k, String(v))
  const headers: Record<string, string> = { 'Content-Type': 'application/json', 'tenant-id': env.TENANT_ID, 'User-Agent': BROWSER_UA }
  if (ep.auth !== 'none' && token) headers['Authorization'] = `Bearer ${token}`
  if (ep.request?.headers) Object.assign(headers, ep.request.headers)
  const start = Date.now()
  try {
    const res = await fetch(url.toString(), { method: ep.method, headers, body: ep.request?.body ? JSON.stringify(ep.request.body) : undefined })
    const data = await res.json().catch(() => null)
    return { status: res.status, data, durationMs: Date.now() - start }
  } catch (e) {
    return { status: 0, data: null, durationMs: Date.now() - start, error: String(e) }
  }
}

const main = async () => {
  const targets = core.getTargets()
  if (targets.length < 2) {
    console.error('需要至少 2 个后端目标。请在 .env.compare 配置 NESTJS_URL / GO_URL / RUST_URL')
    process.exit(1)
  }
  console.log(`对比 ${targets.length} 个后端: ${targets.map((t) => `${t.name}(${t.baseUrl}${t.apiPrefix})`).join(', ')}\n`)

  const tokenMap: Record<string, string> = {}
  for (const t of targets) {
    tokenMap[t.name] = await core.loginAdmin(t)
    console.log(`  ${t.name}: admin 登录 ${tokenMap[t.name] ? 'OK' : 'FAILED'}`)
  }
  console.log('')

  // 登录失败硬退出（防假绿）：qadmin 鉴权失败是 HTTP 200 + body.code=401，空 token 打鉴权接口会被当成正常 2xx
  // 拿去比结构；三端同样未登录会返回一致的 401 形状被误记成 match 报绿。compare 必须在已登录态下跑，任一端登录不上即失败退出。
  const failedLogins = targets.filter((t) => !tokenMap[t.name])
  if (failedLogins.length > 0) {
    console.error(`登录失败: ${failedLogins.map((t) => t.name).join(', ')}。compare 要求所有目标都已登录，否则对比结果不可信，直接失败退出。`)
    process.exit(1)
  }

  console.log('等待运行态恢复（在线 worker / redis-memory 读端可用）...')
  const runtimeNotReady: string[] = []
  for (const t of targets) {
    const ok = await core.waitForRuntimeReady(t, tokenMap[t.name])
    console.log(`  ${t.name}: 运行态 ${ok ? 'READY' : 'TIMEOUT'}`)
    if (!ok) runtimeNotReady.push(t.name)
  }
  console.log('')
  if (runtimeNotReady.length > 0) {
    console.error(`运行态未恢复完成: ${runtimeNotReady.join(', ')}。Redis 已清空后 compare 需要等待在线 worker 恢复、且 redis-memory 读端可用，否则监控端点结果不可信。`)
    process.exit(1)
  }

  // 用参考后端(第一个)解析带参路径的真实 id（三端共库，id 通用）
  const ref = targets[0]
  const getJson = async (path: string, authType: ResolverAuth, query?: Record<string, any>) => {
    const url = new URL(`${ref.baseUrl}${ref.apiPrefix}${path}`)
    if (query) for (const [k, v] of Object.entries(query)) if (v != null) url.searchParams.set(k, String(v))
    const headers: Record<string, string> = { 'Content-Type': 'application/json', 'tenant-id': env.TENANT_ID, 'User-Agent': BROWSER_UA }
    if (authType !== 'none' && tokenMap[ref.name]) headers['Authorization'] = `Bearer ${tokenMap[ref.name]}`
    try { const res = await fetch(url.toString(), { headers }); return await res.json() } catch { return null }
  }
  const resolver = createIdResolver(getJson)

  // 解析路径参数，返回最终 path；解析不到返回 null（调用方按 skip 处理）
  const resolvePath = async (ep: ApiEndpoint): Promise<string | null> => {
    if (!/:(\w+)/.test(ep.path)) return ep.path
    const r = await resolver.resolveParams(ep.path)
    if (r.status !== 'real') return null
    return ep.path.replace(/:(\w+)/g, (_, p) => r.params[p])
  }

  // ===== 第一遍：只读成功端点结构对比 =====
  const results: CompareResult[] = []
  for (const contract of ALL_CONTRACTS) {
    for (const ep of contract.endpoints) {
      if (ep.tags?.includes('skip')) continue
      if (ep.expect && ep.expect !== 'success') continue // 负向放第二遍
      if (ep.method !== 'GET') continue // 只读对比仅打 GET：排除有副作用的 POST/PUT/DELETE 成功端点(如 /proxy/health-check/all)

      const path = await resolvePath(ep)
      if (path == null) {
        results.push({ id: ep.id, module: contract.module, description: ep.description, statuses: {}, diffs: [], verdict: 'skipped', durations: {} })
        continue
      }

      const resp: Record<string, TargetResp> = {}
      for (const t of targets) resp[t.name] = await callTarget(t, ep, path, tokenMap[t.name])

      const statuses: Record<string, number> = {}
      const durations: Record<string, number> = {}
      for (const t of targets) { statuses[t.name] = resp[t.name].status; durations[t.name] = resp[t.name].durationMs }

      const anyError = targets.some((t) => resp[t.name].error || resp[t.name].status === 0)
      const allSameStatus = new Set(Object.values(statuses)).size === 1
      const all2xx = targets.every((t) => resp[t.name].status >= 200 && resp[t.name].status < 300)

      let verdict: CompareResult['verdict']
      let diffs: core.FieldDiff[] = []
      if (anyError) verdict = 'insufficient'
      else if (!allSameStatus) verdict = 'status_mismatch'
      else if (!all2xx) verdict = 'consistent_reject'
      else {
        diffs = core.diffStructures(Object.fromEntries(targets.map((t) => [t.name, resp[t.name].data])))
        verdict = diffs.length === 0 ? 'match' : 'diff'
      }
      results.push({ id: ep.id, module: contract.module, description: ep.description, statuses, diffs, verdict, durations })
    }
  }

  // ===== 第二遍：负向错误契约一致性 =====
  // 负向用例设计上必被拒绝(无 token/非法 body/重复唯一键)，不会成功写库，故打三端安全。
  const negResults: NegResult[] = []
  for (const contract of ALL_CONTRACTS) {
    for (const ep of contract.endpoints) {
      if (ep.tags?.includes('skip')) continue
      if (!ep.expect || ep.expect === 'success') continue

      const path = await resolvePath(ep)
      if (path == null) { negResults.push({ id: ep.id, module: contract.module, description: ep.description, shapes: {}, verdict: 'skipped' }); continue }

      const shapes: Record<string, ErrShape> = {}
      let anyError = false
      for (const t of targets) {
        // unauthorized 用例故意不带 token，验证守卫；validation/bizError 需带 token 才能走到校验/业务逻辑
        const token = ep.expect === 'unauthorized' ? '' : tokenMap[t.name]
        const r = await callTarget(t, ep, path, token)
        if (r.error || r.status === 0) anyError = true
        shapes[t.name] = { status: r.status, code: r.data?.code ?? null, errCode: r.data?.errCode ?? null }
      }
      if (anyError) { negResults.push({ id: ep.id, module: contract.module, description: ep.description, shapes, verdict: 'insufficient' }); continue }

      const keys = targets.map((t) => JSON.stringify(shapes[t.name]))
      const verdict = new Set(keys).size === 1 ? 'match' : 'mismatch'
      negResults.push({ id: ep.id, module: contract.module, description: ep.description, shapes, verdict })
    }
  }

  // ===== 输出 =====
  const by = (v: string) => results.filter((r) => r.verdict === v)
  const match = by('match'), diff = by('diff'), statusMismatch = by('status_mismatch')
  const reject = by('consistent_reject'), skipped = by('skipped'), insufficient = by('insufficient')

  console.log('========== 只读结构对比 ==========\n')
  console.log(`总计 ${results.length} | 一致 ${match.length} | 结构差异 ${diff.length} | 状态码不一致 ${statusMismatch.length} | 一致拒绝 ${reject.length} | 跳过 ${skipped.length} | 数据不足 ${insufficient.length}\n`)

  const printDiff = (title: string, list: CompareResult[]) => {
    if (!list.length) return
    console.log(`---------- ${title} ----------\n`)
    for (const r of list) {
      console.log(`[${r.verdict.toUpperCase()}] ${r.id} — ${r.description}`)
      if (Object.keys(r.statuses).length) console.log(`  status: ${Object.entries(r.statuses).map(([k, v]) => `${k}=${v}`).join(', ')}`)
      for (const d of r.diffs) console.log(`  ${d.type} @ "${d.path}": ${Object.entries(d.backends).map(([k, v]) => `${k}=${v}`).join(', ')}`)
      console.log('')
    }
  }
  printDiff('结构差异（字段缺失/类型不一致）', diff)
  printDiff('状态码不一致', statusMismatch)

  if (match.length) {
    console.log('---------- 一致 ----------\n')
    for (const r of match) console.log(`[OK] ${r.id} (${Object.entries(r.durations).map(([k, v]) => `${k}:${v}ms`).join(' | ')})`)
    console.log('')
  }
  if (reject.length) { console.log('---------- 一致拒绝（所有后端同样 4xx/5xx，未判定）----------'); for (const r of reject) console.log(`  ${r.id}: ${Object.values(r.statuses)[0]}`); console.log('') }
  if (skipped.length) { console.log('---------- 跳过（带参且无真实 id）----------'); for (const r of skipped) console.log(`  ${r.id}`); console.log('') }
  if (insufficient.length) { console.log('---------- 数据不足（某后端无响应/未启动）----------'); for (const r of insufficient) console.log(`  ${r.id}: ${Object.entries(r.statuses).map(([k, v]) => `${k}=${v}`).join(', ')}`); console.log('') }

  // 负向错误契约
  const negMatch = negResults.filter((r) => r.verdict === 'match')
  const negMismatch = negResults.filter((r) => r.verdict === 'mismatch')
  const negSkip = negResults.filter((r) => r.verdict === 'skipped' || r.verdict === 'insufficient')
  console.log('========== 负向错误契约对比（status + code + errCode，不比 msg）==========\n')
  console.log(`总计 ${negResults.length} | 一致 ${negMatch.length} | 不一致 ${negMismatch.length} | 跳过/数据不足 ${negSkip.length}\n`)
  if (negMismatch.length) {
    console.log('---------- 错误契约不一致 ----------\n')
    for (const r of negMismatch) {
      console.log(`[MISMATCH] ${r.id} — ${r.description}`)
      for (const [name, s] of Object.entries(r.shapes)) console.log(`  ${name}: status=${s.status} code=${s.code} errCode=${s.errCode}`)
      console.log('')
    }
  }

  console.log('=============================\n')
  // 结构差异 / 状态码不一致 / 负向错误契约不一致 → 失败退出（可接 CI）
  const failed = diff.length + statusMismatch.length + negMismatch.length
  process.exit(failed > 0 ? 1 : 0)
}

main().catch((e) => { console.error(e); process.exit(1) })

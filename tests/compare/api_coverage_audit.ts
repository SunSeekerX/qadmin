import fs from 'node:fs'
import path from 'node:path'

interface FrontApi {
  file: string
  name: string
  method: string
  path: string
  module: string
}

interface TestHit {
  source: string
  kind: 'contract' | 'lifecycle' | 'helper'
  id?: string
  expect?: string
}

interface AuditRow extends FrontApi {
  key: string
  covered: boolean
  hits: TestHit[]
}

const ROOT = path.resolve(process.cwd(), '..')
const FRONT_FILES = [
  'server_admin_ui/src/admin/libs/http_api.js',
  'server_admin_ui/src/admin/views/biz/nav/http_api.js',
  'server_admin_ui/src/admin/views/biz/proxy_pool/http_api.js',
  'server_admin_ui/src/admin/views/biz/isay/http_api.js',
]
const CONTRACT_DIRS = [
  'tests/contracts/base',
  'tests/contracts/biz',
  'tests/contracts/lifecycle',
]
const HELPER_FILES = [
  'tests/lib/auth.ts',
  'tests/contracts/lifecycle/monitor_destructive.lifecycle.ts',
]

const normalizePath = (value: string) =>
  value
    .replace(/\$\{[^}]+\}/g, ':param')
    .replace(/\/:[a-zA-Z_]\w*/g, '/:param')

const classifyModule = (file: string) => {
  if (file.includes('/views/biz/proxy_pool/')) return 'biz.proxy_pool'
  if (file.includes('/views/biz/nav/')) return 'biz.nav'
  if (file.includes('/views/biz/isay/')) return 'biz.isay'
  return 'admin.shared'
}

const collectFrontApis = (): FrontApi[] => {
  const rows: FrontApi[] = []
  const exportRe = /export const\s+(\w+)\s*=\s*\(([^)]*)\)\s*=>\s*request\s*\(\{([\s\S]*?)\}\)/g
  for (const file of FRONT_FILES) {
    const abs = path.join(ROOT, file)
    const text = fs.readFileSync(abs, 'utf8')
    for (const match of text.matchAll(exportRe)) {
      const [, name, , body] = match
      const method = body.match(/method:\s*'([A-Z]+)'/)?.[1]
      const rawPath = body.match(/url:\s*`([^`]+)`/)?.[1]
        || body.match(/url:\s*'([^']+)'/)?.[1]
        || body.match(/url:\s*"([^"]+)"/)?.[1]
      if (!method || !rawPath) continue
      rows.push({
        file,
        name,
        method,
        path: normalizePath(rawPath),
        module: classifyModule(file),
      })
    }
  }
  return rows
}

const pushHit = (map: Map<string, TestHit[]>, key: string, hit: TestHit) => {
  const list = map.get(key) || []
  list.push(hit)
  map.set(key, list)
}

const collectContractAndLifecycleHits = (): Map<string, TestHit[]> => {
  const hits = new Map<string, TestHit[]>()
  for (const dir of CONTRACT_DIRS) {
    for (const fileName of fs.readdirSync(path.join(ROOT, dir))) {
      const file = path.join(dir, fileName)
      const text = fs.readFileSync(path.join(ROOT, file), 'utf8')
      let currentId = ''
      let currentMethod = ''
      let currentExpect = 'success'
      let currentKind: 'contract' | 'lifecycle' = dir.includes('/lifecycle') ? 'lifecycle' : 'contract'
      for (const line of text.split('\n')) {
        const idMatch = line.match(/id:\s*'([^']+)'/)
        if (idMatch) currentId = idMatch[1]
        const methodMatch = line.match(/method:\s*'([A-Z]+)'/)
        if (methodMatch) currentMethod = methodMatch[1]
        const expectMatch = line.match(/expect:\s*'([^']+)'/)
        if (expectMatch) currentExpect = expectMatch[1]
        const pathMatch = line.match(/path:\s*(?:`([^`]+)`|'([^']+)'|"([^"]+)"|\(ctx\)\s*=>\s*`([^`]+)`)/)
        if (!pathMatch || !currentMethod) continue
        const rawPath = pathMatch[1] || pathMatch[2] || pathMatch[3] || pathMatch[4]
        pushHit(hits, `${currentMethod} ${normalizePath(rawPath)}`, {
          source: file,
          kind: currentKind,
          id: currentId,
          expect: currentExpect,
        })
        currentExpect = 'success'
      }
    }
  }
  return hits
}

const collectHelperHits = (): Map<string, TestHit[]> => {
  const hits = new Map<string, TestHit[]>()

  const authFile = HELPER_FILES[0]
  const authText = fs.readFileSync(path.join(ROOT, authFile), 'utf8')
  for (const match of authText.matchAll(/client\.post\('([^']+)'/g)) {
    pushHit(hits, `POST ${normalizePath(match[1])}`, {
      source: authFile,
      kind: 'helper',
      id: 'login_as',
      expect: 'success',
    })
  }

  const destructiveFile = HELPER_FILES[1]
  const destructiveText = fs.readFileSync(path.join(ROOT, destructiveFile), 'utf8')
  for (const match of destructiveText.matchAll(/ctx\.(get|post|put|del)\((?:`([^`]+)`|'([^']+)')/g)) {
    const helperMethod = match[1] === 'get' ? 'GET' : match[1] === 'post' ? 'POST' : match[1] === 'put' ? 'PUT' : 'DELETE'
    const rawPath = match[2] || match[3]
    pushHit(hits, `${helperMethod} ${normalizePath(rawPath)}`, {
      source: destructiveFile,
      kind: 'helper',
      id: 'monitor_destructive_after',
      expect: 'success',
    })
  }

  return hits
}

const mergeHitMaps = (...maps: Map<string, TestHit[]>[]) => {
  const merged = new Map<string, TestHit[]>()
  for (const map of maps) {
    for (const [key, value] of map.entries()) {
      const list = merged.get(key) || []
      list.push(...value)
      merged.set(key, list)
    }
  }
  return merged
}

const escapeRegex = (value: string) => value.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')

const pathPatternToRegex = (value: string) =>
  new RegExp(`^${value.split('/:param').map(escapeRegex).join('/[^/]+')}$`)

const findHitsForApi = (hits: Map<string, TestHit[]>, method: string, apiPath: string) => {
  const direct = hits.get(`${method} ${apiPath}`)
  if (direct?.length) return direct
  if (!apiPath.includes(':param')) return []

  const matcher = pathPatternToRegex(apiPath)
  const matched: TestHit[] = []
  for (const [key, value] of hits.entries()) {
    const [hitMethod, ...pathParts] = key.split(' ')
    if (hitMethod !== method) continue
    const hitPath = pathParts.join(' ')
    if (matcher.test(hitPath)) matched.push(...value)
  }
  return matched
}

const buildRows = () => {
  const frontApis = collectFrontApis()
  const hits = mergeHitMaps(collectContractAndLifecycleHits(), collectHelperHits())
  return frontApis.map((api) => {
    const key = `${api.method} ${api.path}`
    const rowHits = findHitsForApi(hits, api.method, api.path)
    return {
      ...api,
      key,
      covered: rowHits.length > 0,
      hits: rowHits,
    } satisfies AuditRow
  })
}

const summarizeBoundaryGaps = (rows: AuditRow[]) => {
  const missing = new Set(rows.filter((row) => !row.covered).map((row) => row.key))
  const gaps: string[] = []

  if (missing.has('POST /login')) gaps.push('登录只被 tests/lib/auth.ts 隐式调用，没有失败分支与返回形状断言')
  if (missing.has('POST /logout')) gaps.push('登出没有验证登出后 token 失效')
  if (missing.has('GET /system/tenant/simple-list') || missing.has('GET /system/tenant/get-id-by-website') || missing.has('POST /register')) {
    gaps.push('登录前公共链路仍缺 tenant/simple-list、tenant/get-id-by-website、register 显式测试')
  }
  if (rows.some((row) => row.module === 'biz.proxy_pool' && !row.covered)) {
    gaps.push('proxy_pool 整个管理面基本未测，缺 CRUD、健康检查、分组、统计、TLS、压测以及异常可见性边界')
  }
  if (missing.has('PUT /system/user/resetPwd') || missing.has('PUT /system/user/changeStatus') || missing.has('PUT /system/user/authRole')) {
    gaps.push('用户模块缺重置密码、状态切换、授权角色等非 CRUD 副作用断言')
  }
  if (missing.has('PUT /system/role/dataScope') || missing.has('GET /system/role/authUser/allocatedList') || missing.has('PUT /system/role/authUser/selectAll')) {
    gaps.push('角色模块缺数据权限与授权用户链路，现有 lifecycle 不能证明这些动作正确')
  }
  if (missing.has('DELETE /system/config/refreshCache') || missing.has('DELETE /system/dict/type/refreshCache')) {
    gaps.push('缓存刷新类接口未验证写后副作用，当前只覆盖基础 CRUD')
  }
  if (missing.has('PUT /infra/api-log/error/:param/process') || missing.has('DELETE /infra/api-log/access/clean')) {
    gaps.push('API 日志只查不管，缺错误日志处理和访问日志清理动作验证')
  }
  if (missing.has('POST /system/notify/send-test') || missing.has('PUT /system/notify/message/read') || missing.has('PUT /system/notify/message/read-all')) {
    gaps.push('站内信链路缺发送测试、已读、全部已读、删除、未读数边界')
  }
  if (missing.has('POST /system/mail/send-test') || missing.has('POST /system/sms/send-test') || missing.has('POST /infra/file/upload')) {
    gaps.push('外部依赖接口多数只在 contract 里 skip 记录，没有配套环境化验证策略')
  }
  if (missing.has('GET /tool/gen/:param') || missing.has('POST /tool/gen/importTable') || missing.has('GET /tool/gen/preview/:param')) {
    gaps.push('代码生成模块除了列表外几乎都没测，缺详情、导入、预览、删除、同步库等本地可闭环动作')
  }

  return gaps
}

const printModuleSummary = (rows: AuditRow[]) => {
  const moduleMap = new Map<string, AuditRow[]>()
  for (const row of rows) {
    const list = moduleMap.get(row.module) || []
    list.push(row)
    moduleMap.set(row.module, list)
  }

  const modules = [...moduleMap.entries()].sort((left, right) => left[0].localeCompare(right[0]))
  for (const [module, list] of modules) {
    const covered = list.filter((row) => row.covered).length
    const uncovered = list.length - covered
    console.log(`- ${module}: ${covered}/${list.length} covered, ${uncovered} missing`)
  }
}

const printMissingDetails = (rows: AuditRow[]) => {
  const missingRows = rows.filter((row) => !row.covered)
  for (const row of missingRows) {
    console.log(`- [${row.module}] ${row.method} ${row.path} <- ${row.name} (${row.file})`)
  }
}

const main = () => {
  const rows = buildRows().sort((left, right) => left.key.localeCompare(right.key))
  const total = rows.length
  const covered = rows.filter((row) => row.covered).length
  const uncovered = total - covered
  const boundaryGaps = summarizeBoundaryGaps(rows)

  console.log('API coverage audit')
  console.log(`total=${total} covered=${covered} uncovered=${uncovered}`)
  console.log('')
  console.log('Module summary')
  printModuleSummary(rows)
  console.log('')
  console.log('Boundary gaps')
  for (const gap of boundaryGaps) {
    console.log(`- ${gap}`)
  }
  console.log('')
  console.log('Uncovered APIs')
  printMissingDetails(rows)

  // 门禁：存在未覆盖接口即失败（清单已在上方打印），非 0 退出供 CI 拦截
  if (uncovered > 0) {
    console.error(`\nFAIL: ${uncovered} 个接口未被任何测试覆盖（见上方 Uncovered APIs 清单）`)
    process.exit(1)
  }
}

main()

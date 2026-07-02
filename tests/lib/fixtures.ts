import type { AuthType } from '@/lib/types'

// 带路径参数的端点(如 /system/user/:userId)：先调对应 list 接口取首条真实 id，
// 避免写死 '1' 撞库导致 4xx/空数据。解析不到 → 标记 skip，由调用方显式跳过。
// 同时被 cases(runContractCases) 与 compare(run_compare) 复用，故与 HTTP 客户端解耦：调用方提供 getJson。

export type ResolverAuth = AuthType

export interface ListSource {
  arrayAt: string // 数组在响应里的点分路径：分页为 'data.rows'，树/列表为 'data'
  authType: ResolverAuth
  idField?: string // 默认 'id'
  query?: Record<string, any>
}

// 各 list 接口如何取数组与 id（路径不含 /api 前缀）。key 为 list 接口路径。
export const LIST_SOURCES: Record<string, ListSource> = {
  '/system/user/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'userId', query: { pageNum: 1, pageSize: 1 } },
  '/system/role/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'roleId', query: { pageNum: 1, pageSize: 1 } },
  '/system/post/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'postId', query: { pageNum: 1, pageSize: 1 } },
  '/system/notice/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'noticeId', query: { pageNum: 1, pageSize: 1 } },
  '/system/config/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'configId', query: { pageNum: 1, pageSize: 1 } },
  '/system/dict/type/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'dictId', query: { pageNum: 1, pageSize: 1 } },
  '/system/dict/data/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'dictCode', query: { pageNum: 1, pageSize: 1, dictType: 'sys_normal_disable' } },
  '/system/menu/list': { arrayAt: 'data', authType: 'admin', idField: 'menuId' },
  '/system/dept/list': { arrayAt: 'data', authType: 'admin', idField: 'deptId' },
  '/monitor/job/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'jobId', query: { pageNum: 1, pageSize: 1 } },
  '/system/tenant/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'tenantId', query: { pageNum: 1, pageSize: 1 } },
  '/system/tenant-package/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'packageId', query: { pageNum: 1, pageSize: 1 } },
  '/system/mail/template/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'id', query: { pageNum: 1, pageSize: 1 } },
  '/system/sms/template/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'id', query: { pageNum: 1, pageSize: 1 } },
  '/system/social/client/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'id', query: { pageNum: 1, pageSize: 1 } },
  '/system/notify/template/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'id', query: { pageNum: 1, pageSize: 1 } },
  '/system/sensitive-word/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'id', query: { pageNum: 1, pageSize: 1 } },
  '/tool/gen/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'tableId', query: { pageNum: 1, pageSize: 1 } },
  '/isay/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'id', query: { pageNum: 1, pageSize: 1 } },
  '/nav/categories': { arrayAt: 'data.rows', authType: 'admin', idField: 'id', query: { pageNum: 1, pageSize: 1 } },
  '/nav/websites': { arrayAt: 'data', authType: 'admin', idField: 'id' },
  '/proxy/tls-profiles/list': { arrayAt: 'data.rows', authType: 'admin', idField: 'id' },
}

const PARAM_LIST_SOURCES: Record<string, string> = {
  '/system/user/authRole/:userId': '/system/user/list',
  '/system/dept/roleDeptTreeselect/:roleId': '/system/role/list',
  '/system/menu/roleMenuTreeselect/:roleId': '/system/role/list',
  '/system/tenant/:id': '/system/tenant/list',
  '/system/tenant-package/:id': '/system/tenant-package/list',
  '/tool/gen/preview/:tableId': '/tool/gen/list',
  '/isay/:id': '/isay/list',
  '/nav/categories/:id': '/nav/categories',
  '/nav/websites/:id': '/nav/websites',
  '/nav/categories/:categoryId/websites': '/nav/categories',
  '/nav/categories/:categoryId/websites/paging': '/nav/categories',
  '/proxy/tls-profiles/:id': '/proxy/tls-profiles/list',
}

const getAt = (obj: any, dotted: string): any =>
  dotted.split('.').reduce((acc, k) => (acc == null ? acc : acc[k]), obj)

// 稳健取数组：按 arrayAt → 顶层 rows → data → data 下首个数组 → 顶层首个数组
const extractArray = (json: any, arrayAt: string): any[] | null => {
  const direct = getAt(json, arrayAt)
  if (Array.isArray(direct)) return direct
  if (Array.isArray(json?.rows)) return json.rows
  if (Array.isArray(json?.data)) return json.data
  const d = json?.data
  if (d && typeof d === 'object') for (const v of Object.values(d)) if (Array.isArray(v)) return v as any[]
  for (const v of Object.values(json ?? {})) if (Array.isArray(v)) return v as any[]
  return null
}

export type GetJson = (path: string, authType: ResolverAuth, query?: Record<string, any>) => Promise<any>

export interface ResolveReal { status: 'real'; params: Record<string, string>; usedReal: boolean }
export interface ResolveSkipR { status: 'skip'; reason: string }
export interface ResolvePlaceholder { status: 'placeholder'; params: Record<string, string>; reason: string }
export type ResolveResult = ResolveReal | ResolveSkipR | ResolvePlaceholder

// 路径里 :param 之前的静态前缀作为 list 路径（通用"去末段"规则）
const genericListPath = (path: string, param: string): string => {
  const idx = path.indexOf(`/:${param}`)
  return idx <= 0 ? '' : path.slice(0, idx) + '/list'
}

export const createIdResolver = (getJson: GetJson) => {
  const cache = new Map<string, string | null>()

  const resolveListId = async (listPath: string): Promise<string | null> => {
    if (cache.has(listPath)) return cache.get(listPath)!
    cache.set(listPath, null)
    const src = LIST_SOURCES[listPath]
    if (!src) return null
    let id: string | null = null
    try {
      const json = await getJson(listPath, src.authType, src.query)
      const arr = extractArray(json, src.arrayAt)
      if (arr && arr.length > 0) {
        const v = arr[0][src.idField ?? 'id']
        if (v != null) id = String(v)
      }
    } catch {
      id = null
    }
    cache.set(listPath, id)
    return id
  }

  const resolveParams = async (path: string): Promise<ResolveResult> => {
    const params: Record<string, string> = {}
    let usedReal = false
    const noSource: string[] = []
    const sourceEmpty: string[] = []
    const names = [...path.matchAll(/:(\w+)/g)].map((m) => m[1])
    for (const name of names) {
      const lp = PARAM_LIST_SOURCES[path] || genericListPath(path, name)
      if (!lp || !LIST_SOURCES[lp]) { noSource.push(name); continue }
      const id = await resolveListId(lp)
      if (id == null) { sourceEmpty.push(name); continue }
      params[name] = id
      usedReal = true
    }
    if (sourceEmpty.length > 0) return { status: 'skip', reason: `:${sourceEmpty.join(',')} 解析失败(对应 list 无数据)` }
    if (noSource.length > 0) return { status: 'placeholder', params, reason: `:${noSource.join(',')} 无 id 来源` }
    return { status: 'real', params, usedReal }
  }

  return { resolveParams }
}

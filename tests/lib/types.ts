import type { ZodType } from 'zod'

// 认证类型：qadmin 基座只有后台管理员 / 无需登录两种
export type AuthType = 'admin' | 'none'

export type HttpMethod = 'GET' | 'POST' | 'PUT' | 'DELETE'

// 响应范式：
// 'wrapped' = AjaxResult 包装 → { code, msg, ...data }（单对象在 data，分页 rows/total 在顶层）
// 'raw'     = @Keep() 原样返回（如验证码图片）
// 'error'   = 业务异常 → { code(非200), msg }（HTTP 仍可能 200）
export type ResponseMode = 'wrapped' | 'raw' | 'error'

// 端点期望结果（实测三种业务异常形态各不同，见 lib/README）：
// - success(默认): HTTP 2xx + body.code=200 + schema 通过
// - unauthorized : HTTP 200 + body.code=401（鉴权失败被 ApiException 压成 HTTP 200）
// - validation   : HTTP 400 + body.code=400 + errCode=VALIDATION_FAILED（DTO 校验失败）
// - bizError     : HTTP 200 + body.code 非 200（重复唯一键/非法状态等业务异常）
// - forbidden    : HTTP 403 + body.code=403 + errCode（越权/租户不存在/缓存命名空间白名单拒绝等安全拒绝）
export type ExpectKind = 'success' | 'unauthorized' | 'validation' | 'bizError' | 'notFound' | 'forbidden'

export interface ApiEndpoint {
  id: string
  method: HttpMethod
  path: string
  description: string
  auth: AuthType
  responseMode?: ResponseMode
  // 期望结果，默认 success。负向用例（鉴权/校验/业务异常）据此切换断言口径
  expect?: ExpectKind
  request?: {
    query?: Record<string, any>
    body?: Record<string, any>
    params?: Record<string, string>
    headers?: Record<string, string>
  }
  response: {
    status: number
    schema: ZodType<any>
  }
  // 标 'skip' 的端点不参与运行（写操作/破坏性/未实现）
  tags?: string[]
}

export interface Contract {
  module: string
  endpoints: ApiEndpoint[]
}

export const defineContract = (contract: Contract): Contract => contract

// ========== Lifecycle（CRUD 闭环） ==========
// 写操作闭环：create→get→update→delete 串联，步骤间共享 ctx（主要传 create 后反查到的真实 id）。
// 数据按端加前缀(TEST_PREFIX=qa_test_<后端>_)，afterAll 兜底清理；前缀只隔离新建行，写套件须单后端串行（见 CLAUDE.md）。
// 写接口返回 HTTP 404/501（被承诺对齐 NestJS 的后端缺该接口）→ 判失败暴露同构缺口（见 lifecycle_runner），不再静默 skip。

export interface LifecycleCtx {
  // 步骤间传值：create 反查 id、列表取数等都塞这里，后续步骤用 (ctx) => ... 读取
  vars: Record<string, any>
  token?: string
  // 发请求的能力由 runner 注入，步骤内可直接用（如 create 后调 list 反查 id）。
  // 所有 helper 每次读 ctx.token（不闭包旧值），重登后即时生效
  get: (path: string, query?: Record<string, any>) => Promise<any>
  // cleanup 兜底删除用（按 id 删残留 qa_test_ 数据）
  del: (path: string) => Promise<any>
  // POST（建测试用户/造会话用）
  post: (path: string, body?: any) => Promise<any>
  // PUT（触发任务等更新操作用）
  put: (path: string, body?: any) => Promise<any>
  request: (options: { method: HttpMethod; path: string; query?: Record<string, any>; body?: any; rawBody?: any; headers?: Record<string, string> }) => Promise<{ status: number; data: any }>
  // 登录任意账号返回其 token（默认 admin）。强退测试用测试用户登录造独立会话
  login: (username?: string, password?: string) => Promise<string>
  // 用指定 token 发 GET，返回 { status, data }（验证被强退 token 已失效需要它，不能用 ctx.token）
  probe: (path: string, token: string, query?: Record<string, any>) => Promise<{ status: number; data: any }>
}

export interface LifecycleStep {
  id: string
  description: string
  method: HttpMethod
  // 路径可为静态串，或依赖 ctx 动态生成（如 `/system/post/${ctx.vars.postId}`）
  path: string | ((ctx: LifecycleCtx) => string)
  body?: Record<string, any> | ((ctx: LifecycleCtx) => Record<string, any>)
  // multipart/FormData 请求体（绕过 JSON 序列化，直接传 rawBody 给 http_client）
  rawBody?: FormData | ((ctx: LifecycleCtx) => FormData)
  query?: Record<string, any> | ((ctx: LifecycleCtx) => Record<string, any>)
  expect?: ExpectKind
  response: { schema: ZodType<any> }
  // 步骤成功后回调：把响应里需要的值写进 ctx.vars 供后续步骤用
  after?: (data: any, ctx: LifecycleCtx) => void | Promise<void>
}

export interface Lifecycle {
  module: string
  steps: LifecycleStep[]
  // afterAll 兜底清理（如按 qa_test_ 前缀删残留），失败不影响测试结论
  cleanup?: (ctx: LifecycleCtx) => Promise<void>
}

export const defineLifecycle = (lifecycle: Lifecycle): Lifecycle => lifecycle

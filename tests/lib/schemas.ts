import { z } from 'zod'

// AjaxResult 公共字段：{ code:200, msg, ... }
export const okBase = { code: z.literal(200), msg: z.string() }

// 仅成功（不强约束业务字段）
export const ok = () => z.object({ ...okBase }).passthrough()

// 分页响应：data 包裹 {rows, total}
export const paged = (row: z.ZodTypeAny = z.object({}).passthrough()) =>
  z.object({ ...okBase, data: z.object({ rows: z.array(row), total: z.number() }).passthrough() }).passthrough()

// 单对象响应：data 包裹
export const dataObj = (data: z.ZodTypeAny = z.any()) =>
  z.object({ ...okBase, data }).passthrough()

// 列表类（不确定分页还是 data 数组的，如树）：两种都接受
export const listish = (row: z.ZodTypeAny = z.any()) =>
  z.union([
    z.object({ ...okBase, data: z.object({ rows: z.array(row), total: z.number() }).passthrough() }).passthrough(),
    z.object({ ...okBase, data: z.array(row) }).passthrough(),
  ])

// 业务错误：code 非 200 + 有 msg（用于"重复/非法应失败"类断言）
export const bizError = () =>
  z.object({ code: z.number().refine((c) => c !== 200, '期望业务失败码'), msg: z.string().min(1) }).passthrough()

// 鉴权失败：HTTP 200 + body.code=401（ApiException 把 401 压成 HTTP 200，真实码在 body）
export const unauthorized = () =>
  z.object({ code: z.literal(401), msg: z.string().min(1) }).passthrough()

// 校验失败：HTTP 400 + body.code=400 + errCode=VALIDATION_FAILED（全局 ValidationPipe）
export const validationError = () =>
  z.object({ code: z.literal(400), msg: z.string().min(1), errCode: z.literal('VALIDATION_FAILED') }).passthrough()

// 安全拒绝：HTTP 403 + body.code=403（越权/租户不存在/缓存命名空间白名单拒绝；errCode 如 FORBIDDEN/TENANT_NOT_EXIST）
export const forbiddenError = () =>
  z.object({ code: z.literal(403), msg: z.string().min(1) }).passthrough()

// 路由不存在：HTTP 404 + body.code=404（框架级 not found，统一信封）
export const notFoundError = () =>
  z.object({ code: z.literal(404), msg: z.string().min(1) }).passthrough()

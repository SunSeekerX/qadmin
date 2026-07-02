import type { ZodType } from 'zod'

export interface ValidationSuccess { success: true; data: any }
export interface ValidationFailure { success: false; error: string; issues: Array<{ path: string; message: string }> }
export type ValidationResult = ValidationSuccess | ValidationFailure

// 用 zod schema 校验响应数据结构，返回可读的失败路径
export const validateResponse = (data: unknown, schema: ZodType<any>): ValidationResult => {
  const result = schema.safeParse(data)
  if (result.success) return { success: true, data: result.data }
  const issues = result.error.issues.map((issue) => ({ path: issue.path.join('.'), message: issue.message }))
  const error = issues.map((i) => `  ${i.path || '(root)'}: ${i.message}`).join('\n')
  return { success: false, error, issues }
}

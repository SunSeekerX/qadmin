// 统一业务错误码注册表 —— 跨后端共享的对外契约
// 对象 key = 对外语义错误码（写入信封 errCode 字段，语言无关，客户端可 key off 它）
// def.key = i18n catalog key（按当前请求语言渲染 msg，见 locales.ts）
// def.status = 传给 ApiException 的状态码：省略=默认(HTTP 200 / body code 500)；401=会话失效(body code 401，前端触发重新登录)；其余按 HTTP 语义
//
// [人工决策-2026-06-14 18:09:40] i18n 错误码路线：不引 nestjs-i18n，扩展自研 i18n（见 ./i18n.ts）
// 理由：自研内核(AsyncLocalStorage 协商 + catalog + 回退链 + 占位)已等价 nestjs-i18n 核心；
//   错误码 + catalog 是跨 8 套后端(NestJS/Go/Rust/Py/PHP/Java/Kotlin/C#)的语言无关契约，
//   须可被各语言后端复用，不绑定 NestJS 专属目录格式；且符合项目 KISS/YAGNI，扩展自研仅数十行即满足需求。
import { ApiException } from 'src/common/types'

import { t } from './i18n'

interface BizErrorDef {
  key: string
  status?: number
}

// 注册新错误码：加一行，并在 locales.ts 各语言包补齐 def.key
export const bizErrors = {
  // 登录流程（默认状态码：HTTP 200 / body code 500）
  CAPTCHA_ERROR: { key: 'captcha.error' },
  USER_PASSWORD_ERROR: { key: 'user.password_error' },
  TENANT_MISSING: { key: 'tenant.missing' },
  // 会话/令牌校验失败（body code 401，前端触发重新登录）
  SESSION_EXPIRED: { key: 'common.unauthorized', status: 401 },
  USER_INFO_CHANGED: { key: 'user.info_changed', status: 401 },
  USER_NOT_EXIST: { key: 'user.not_exist_or_deleted', status: 401 },
  USER_DISABLED: { key: 'user.disabled', status: 401 },
  TENANT_CHANGED: { key: 'tenant.changed', status: 401 },
  // 通用
  FORBIDDEN: { key: 'common.forbidden', status: 403 },
  NOT_FOUND: { key: 'common.not_found' },
  VALIDATION_FAILED: { key: 'common.validation_failed', status: 400 },
  // 租户校验（认证链路 validTenant：不存在/停用/过期拒绝登录 → 403）
  TENANT_NOT_EXIST: { key: 'tenant.not_exist', status: 403 },
  TENANT_DISABLED: { key: 'tenant.disabled', status: 403 },
  TENANT_EXPIRED: { key: 'tenant.expired', status: 403 },
} satisfies Record<string, BizErrorDef>

// 抛业务异常：errCode = 对外语义码，msg 按当前请求语言渲染
export const bizError = (code: keyof typeof bizErrors, args?: Record<string, string | number>) => {
  const def: BizErrorDef = bizErrors[code]
  return new ApiException(t(def.key, args), def.status, code)
}

// 校验失败：① DTO 显式 message 是 catalog key → 翻译；② 按 class-validator 约束名查 validation.*（带 {property} 插值）；③ 回退原始 validator 文案 / 通用兜底。带 errCode=VALIDATION_FAILED
export const validationError = (rawMessage?: string, constraintName?: string, property?: string) => {
  const args = { property: property ?? '' }
  const status = bizErrors.VALIDATION_FAILED.status
  if (rawMessage) {
    const byKey = t(rawMessage, args)
    if (byKey !== rawMessage) return new ApiException(byKey, status, 'VALIDATION_FAILED')
  }
  if (constraintName) {
    const key = `validation.${constraintName}`
    const byConstraint = t(key, args)
    if (byConstraint !== key) return new ApiException(byConstraint, status, 'VALIDATION_FAILED')
  }
  return new ApiException(rawMessage || t('common.validation_failed'), status, 'VALIDATION_FAILED')
}

import { Request } from 'express'

import { ApiException } from 'src/common/types'

// 取客户端真实 IP：优先 X-Forwarded-For（经 nginx 反代），回退 socket 远端地址，去掉 IPv4-mapped 前缀
export const getReqIP = (req: Request): string =>
  ((req.headers['x-forwarded-for'] as string) || req.socket.remoteAddress || '').replace('::ffff:', '')

// 可选正整数 query 参数解析：缺省/空串→undefined，非法→400（不静默退回"全部"）。
// [人工决策-2026-08-05 10:52:31] 自 llysc 同步。只接受纯 ASCII 十进制数字串（/^\d+$/ 的 \d 即 [0-9]，
// 无空白、无 +/- 符号、无小数点/指数）、> 0、且 ≤ MAX_SAFE_INTEGER。
// 不能用 Number()/Number.isInteger 打头：'1.0'/'1e3'/' 1 ' 在 JS 会被吞成合法整数。
// 静默兜底同样有害：坏值退回"不筛选"会让按 id 收窄的统计口径悄悄变成全量，数字看着正常却是错的。
export const parsePositiveIntQuery = (raw: string | undefined, field: string): number | undefined => {
  if (raw === undefined || raw === '') return undefined
  if (!/^\d+$/.test(raw)) throw new ApiException(`${field} 非法`, 400)
  const n = Number(raw)
  if (!Number.isSafeInteger(n) || n <= 0) throw new ApiException(`${field} 非法`, 400)
  return n
}

// 文本 query 归一化：前后空白无业务语义，trim 后空串归 undefined（等价未传）
export const TrimQuery = ({ value }: { value: unknown }): string | undefined => {
  if (typeof value !== 'string') return value as string | undefined
  const trimmed = value.trim()
  return trimmed === '' ? undefined : trimmed
}

// 同 TrimQuery 再降小写：给大小写不敏感比较的枚举字段（如 sortOrder）用
export const TrimLowerQuery = ({ value }: { value: unknown }): string | undefined => {
  const trimmed = TrimQuery({ value })
  return trimmed?.toLowerCase()
}

// DTO 版：给 query 里的可选正整数字段用 @Transform(PositiveIntQuery('roleId')) @IsOptional() 装上同一判据。
// 必须用 @Transform 而非 @Type(() => Number) + @IsInt() @Min(1)：@Type 的 Number() 强转先于校验发生，
// '+1'/'1.0'/'1e3'/' 1 ' 都会被吞成合法整数再通过 @IsInt()。判据直接委托 parsePositiveIntQuery，不另抄一份
export const PositiveIntQuery = (field: string) => ({ value }: { value: unknown }): number | undefined => {
  if (value === undefined || value === null || value === '') return undefined
  // 已是 number 的场景(非 query 来源/测试直传)：仍按同一上下界断言，避免绕过
  if (typeof value === 'number') {
    if (!Number.isSafeInteger(value) || value <= 0) throw new ApiException(`${field} 非法`, 400)
    return value
  }
  if (typeof value !== 'string') throw new ApiException(`${field} 非法`, 400)
  return parsePositiveIntQuery(value, field)
}

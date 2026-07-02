import { DateTime, Settings } from 'luxon'
import { Decimal } from 'decimal.js'
import currency from 'currency.js'

import { env } from './env.js'

Decimal.set({ toExpNeg: -100, toExpPos: 100 })

// 相对时间等本地化输出用中文(对齐原 dayjs locale zh-cn)
Settings.defaultLocale = 'zh-CN'

// UTC 输入 → 业务时区 luxon DateTime；兼容 ISO/SQL 字符串、Date、毫秒
const utcToBiz = (d) => {
  if (d instanceof Date) return DateTime.fromJSDate(d).setZone(env.bizTimezone)
  if (typeof d === 'number') return DateTime.fromMillis(d).setZone(env.bizTimezone)
  const iso = DateTime.fromISO(d, { zone: 'utc' })
  return (iso.isValid ? iso : DateTime.fromSQL(d, { zone: 'utc' })).setZone(env.bizTimezone)
}

// 统一时间格式化：后端存 UTC，前端按 VITE_BIZ_TIMEZONE 显示，空值返回 '-'
export const formatDateTime = (d) => d ? utcToBiz(d).toFormat('yyyy-MM-dd HH:mm:ss') : '-'
export const formatDateTimeShort = (d) => d ? utcToBiz(d).toFormat('yyyy-MM-dd HH:mm') : '-'
export const formatDate = (d) => d ? utcToBiz(d).toFormat('yyyy-MM-dd') : '-'
// 自定义格式的 UTC → 业务时区格式化(odd 格式用，如 'MM-dd HH:mm' / 'HH:mm:ss')
export const formatUtc = (d, fmt) => d ? utcToBiz(d).toFormat(fmt) : '-'

// 金额/数值小数格式化: 默认 2 位, 空值按 0 计
export const formatDecimal = (v, digits = 2) => new Decimal(v || 0).toFixed(digits)

export { DateTime, Decimal, currency }

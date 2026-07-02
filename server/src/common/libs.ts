// 第三方库统一配置导出(参考 llysc)：时间库 luxon，全项目从 src/libs 导入 DateTime/luxonFrom；
// 业务时区格式化封装在 env.ts(formatBizTime/bizDateRangeWhere)
import { DateTime, Settings } from 'luxon'

// 相对时间等本地化输出用中文(对齐原 dayjs locale zh-cn)
Settings.defaultLocale = 'zh-CN'

// 任意输入 → luxon DateTime(兼容旧 dayjs(date) 入参：Date / 毫秒 / ISO 或 SQL 字符串 / 缺省取当前)
export const luxonFrom = (v?: Date | string | number): DateTime => {
  if (v === undefined) return DateTime.now()
  if (v instanceof Date) return DateTime.fromJSDate(v)
  if (typeof v === 'number') return DateTime.fromMillis(v)
  const iso = DateTime.fromISO(v)
  return iso.isValid ? iso : DateTime.fromSQL(v)
}

export { DateTime }

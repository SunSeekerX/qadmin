// 数字显示格式化的单一实现收口.
// DEC_20260810_061207 K/M/B 等格式化只许本文件一份;admin/client tools.js 桥接 re-export.

import { Decimal } from './lib.js'

// 入参归一:空/非法串按 0,避免 Decimal 抛崩展示层.
// DEC_20260810_084152 本文件所有函数一律经此归一,不在各函数各写判空.
const toDec = (v) => {
  if (v === null || v === undefined || v === '') return new Decimal(0)
  try {
    return new Decimal(v)
  } catch {
    return new Decimal(0)
  }
}

// BIGINT 安全比较(返 -1/0/1)与累加.
// DEC_20260810_080327 后端 BIGINT 保字符串,比较/累加禁止落 JS Number.
export const cmpBig = (a, b) => toDec(a).comparedTo(toDec(b))

// sumBig 返 Decimal 字符串,供 formatBytes/formatThousands 直接消费
export const sumBig = (rows, pick) => rows.reduce((acc, row) => acc.plus(toDec(pick(row))), new Decimal(0)).toFixed()

// 千分位精确值(tooltip/详情).
// DEC_20260810_074109 全程 Decimal 不落 Number,手动插逗号,锁 en-US 形态.
export const formatThousands = (v) => {
  const [intPart, fracPart] = toDec(v).toFixed().split('.')
  const sign = intPart.startsWith('-') ? '-' : ''
  const digits = sign ? intPart.slice(1) : intPart
  const grouped = digits.replace(/\B(?=(\d{3})+(?!\d))/g, ',')
  return sign + grouped + (fracPart ? '.' + fracPart : '')
}

// 去尾零:小值两位去零,>=1000 取整.
// DEC_20260810_064118 用于徽章进度等"目标可能带小数"并排展示.
export const formatTrimmed = (v) => {
  const n = toDec(v)
  return n.gte(1000) ? n.toFixed(0) : n.toFixed(2).replace(/\.?0+$/, '')
}

// 定位数小数;null 返 '0'(与金额补零的 lib.formatMoneyDecimal 有意不合并).
// DEC_20260810_064118 空值裸 '0' 是既有调用面行为,不改成补零.
export const formatDecimal = (v, digits = 2) => (v == null ? '0' : toDec(v).toFixed(digits))

// K/M/B 压缩;进位夹取防 1000.0K,用 Decimal 防大数失精
export const formatNumber = (v) => {
  if (!v) return '0'
  // 走 toDec 不裸 new Decimal:!v 挡住了空串与 0,但挡不住 'abc' 这类非法串(会抛)
  const n = toDec(v)
  if (n.gte(1e9)) return n.div(1e9).toFixed(1) + 'B'
  if (n.gte(1e6)) {
    const m = n.div(1e6).toFixed(1)
    return Number(m) >= 1000 ? n.div(1e9).toFixed(1) + 'B' : m + 'M'
  }
  if (n.gte(1e3)) {
    const k = n.div(1e3).toFixed(1)
    return Number(k) >= 1000 ? n.div(1e6).toFixed(1) + 'M' : k + 'K'
  }
  return n.toString()
}

const trimUnit = (dec, digits, suffix) => dec.toFixed(digits).replace(/\.?0+$/, '') + suffix

// 人类可读紧凑 Token 长度(如上下文长度):<1K 原样,K 档最多 1 位去尾零,M/B 档最多 2 位去尾零,含跨档进位夹取.
// 例: 856 -> "856", 12000 -> "12K", 12345 -> "12.3K", 128000 -> "128K", 999950 -> "1M", 1050000 -> "1.05M"
export const formatHumanTokens = (v) => {
  const n = toDec(v)
  if (n.lte(0)) return '0'
  if (n.lt(1e3) && Number(n.toFixed(0)) < 1000) return n.toFixed(0)
  if (n.lt(1e6)) {
    const k = n.div(1e3)
    if (Number(k.toFixed(1)) >= 1000) return trimUnit(n.div(1e6), 2, 'M')
    return trimUnit(k, 1, 'K')
  }
  if (n.lt(1e9)) {
    const m = n.div(1e6)
    if (Number(m.toFixed(2)) >= 1000) return trimUnit(n.div(1e9), 2, 'B')
    return trimUnit(m, 2, 'M')
  }
  return trimUnit(n.div(1e9), 2, 'B')
}

export const formatCount = (value) => {
  const count = toDec(value)
  if (count.lt(10000)) return formatThousands(count)
  const units = ['', '万', '亿', '万亿']
  let scaled = count, index = 0
  while (scaled.gte(10000) && index < units.length - 1) { scaled = scaled.div(10000); index++ }
  if (scaled.toDecimalPlaces(2).gte(10000) && index < units.length - 1) { scaled = scaled.div(10000); index++ }
  return scaled.toFixed(2).replace(/\.?0+$/, '') + units[index]
}

export const formatDuration = (value) => {
  const milliseconds = toDec(value)
  if (milliseconds.lt(1000)) return formatThousands(milliseconds) + ' ms'
  const seconds = milliseconds.div(1000).toDecimalPlaces(2)
  const text = (number) => number.toFixed(2).replace(/\.?0+$/, '')
  if (seconds.lt(60)) return text(seconds) + ' 秒'
  const minutes = seconds.div(60).floor(), remainder = seconds.mod(60)
  if (minutes.lt(60)) return minutes.toFixed(0) + ' 分 ' + text(remainder) + ' 秒'
  if (seconds.lt(86400)) return text(seconds.div(3600)) + ' 小时'
  return text(seconds.div(86400)) + ' 天'
}

// 字节量:1024 进制;B=0 位,KB/MB=1 位,GB/TB=2 位.
// DEC_20260810_064118 统一 1024 与配额/磁盘口径自洽,与 formatNumber 分家.
const BYTE_UNITS = ['B', 'KB', 'MB', 'GB', 'TB']
const BYTE_DIGITS = [0, 1, 1, 2, 2]
export const formatBytes = (v) => {
  const n = Number(v) || 0
  if (n <= 0) return '0 B'
  // TB 为止:再往上没有展示面(单表最大量级是 CH 的百 GB),加了就是没人验证过的分支
  let value = n
  let unitIndex = 0
  while (value >= 1024 && unitIndex < BYTE_UNITS.length - 1) {
    value /= 1024
    unitIndex++
  }
  // DEC_20260810_074109 跨档进位夹取,与 formatNumber 同一条规则
  // 先选档再 toFixed 会让边界值四舍五入到本档上限,显示成不该存在的数 --
  //   1024^3-1 -> "1024.0 MB"(应为 1.00 GB),1024^4-1 -> "1024.00 GB",1023.5 -> "1024 B".
  // 这个错会漏进上传限制提示(file_uploader validateFile 的 max/min 文案),
  // 用户看到"上限 1024.0 MB"而实际配额是 1 GiB.收口前 23 份副本全都有这个洞
  if (Number(value.toFixed(BYTE_DIGITS[unitIndex])) >= 1024 && unitIndex < BYTE_UNITS.length - 1) {
    value /= 1024
    unitIndex++
  }
  return value.toFixed(BYTE_DIGITS[unitIndex]) + ' ' + BYTE_UNITS[unitIndex]
}

// 传输速率:字节量 + /s,收口 file_uploader 的 formatSpeed
export const formatSpeed = (bytesPerSecond) => formatBytes(bytesPerSecond) + '/s'

// MB 定标:固定以 MB 为单位(不自动换档),用于同一根轴/同一列要求单位统一可比的场景
// -- 换档会让 512KB 与 2GB 在同一列显示成 "512.0 KB" 与 "2.0 GB",纵向扫读时无法直接比大小.
// 收口 cache_tab / worker_monitor_tab / monitor-resource 三份 formatMB(原实现均为裸除 1048576)
export const formatMB = (v) => ((Number(v) || 0) / 1048576).toFixed(1)

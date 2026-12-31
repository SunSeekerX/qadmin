// 分页挡位与偏好归一化纯逻辑（与 Go/NestJS/Rust 共享 1..=1000 契约，可独立单测）
export const MIN_PAGE_SIZE = 1
export const DEFAULT_PAGE_SIZE = 10
export const MAX_PAGE_SIZE = 1000
export const DEFAULT_PAGE_SIZES = [10, 20, 30, 50, 100, 200, 300, 500, 1000]

// 过滤并去重合法分页挡位（1..=MAX_PAGE_SIZE）；全量非法时回落默认挡位
export const normalizePageSizes = (rawSizes) => {
  if (!Array.isArray(rawSizes)) return [...DEFAULT_PAGE_SIZES]
  const seen = new Set()
  const valid = []
  for (const item of rawSizes) {
    const n = Number(item)
    if (!Number.isInteger(n) || n < MIN_PAGE_SIZE || n > MAX_PAGE_SIZE || seen.has(n)) continue
    seen.add(n)
    valid.push(n)
  }
  return valid.length ? valid : [...DEFAULT_PAGE_SIZES]
}

const snapToSupportedTier = (size, sortedTiers) => {
  if (sortedTiers.includes(size)) return size
  const upper = sortedTiers[sortedTiers.length - 1]
  if (size > upper) return upper
  for (let i = sortedTiers.length - 1; i >= 0; i--) {
    if (sortedTiers[i] <= size) return sortedTiers[i]
  }
  return sortedTiers[0]
}

// 按当前支持挡位解析合法 pageSize：命中原值直接返回，超出支持范围显式纠正到合法挡位
export const resolveSupportedPageSize = (size, supportedSizes = DEFAULT_PAGE_SIZES, fallback = DEFAULT_PAGE_SIZE) => {
  const tiers = normalizePageSizes(supportedSizes)
  const sorted = [...tiers].sort((a, b) => a - b)
  const candidate = Number(size)
  if (Number.isInteger(candidate) && candidate >= MIN_PAGE_SIZE) {
    return snapToSupportedTier(candidate, sorted)
  }
  const fallbackNum = Number(fallback)
  if (Number.isInteger(fallbackNum) && fallbackNum >= MIN_PAGE_SIZE) {
    return snapToSupportedTier(fallbackNum, sorted)
  }
  return sorted[0]
}

// 对服务端下发的用户分页偏好逐项校验，返回归一化结果及需要回写纠正的条目
export const reconcilePaginationPrefs = (rawPagination, supportedSizes = DEFAULT_PAGE_SIZES) => {
  const normalized = {}
  const corrections = []
  if (!rawPagination || typeof rawPagination !== 'object') {
    return { normalized, corrections }
  }
  const tiers = normalizePageSizes(supportedSizes)
  const sorted = [...tiers].sort((a, b) => a - b)
  for (const [key, rawValue] of Object.entries(rawPagination)) {
    const parsed = Number(rawValue)
    if (!Number.isInteger(parsed) || parsed < MIN_PAGE_SIZE) continue
    const corrected = snapToSupportedTier(parsed, sorted)
    normalized[key] = corrected
    if (corrected !== parsed) {
      corrections.push({ key, previous: parsed, size: corrected })
    }
  }
  return { normalized, corrections }
}

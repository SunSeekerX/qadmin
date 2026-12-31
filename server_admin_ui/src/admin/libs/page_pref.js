// src/utils/page_pref.js
// 分页挡位配置 + 按位置记忆 pageSize
// [人工决策-2026-06-11 17:31:00] 挡位全集 10~1000，实际显示哪些挡位由系统配置 pagination_page_sizes_admin 控制；
// 各分页位置一个唯一 key（如 system:user），用户切换挡位后按 key 记忆；
// 本项目纯管理后台始终登录态，记忆存 DB（sys_ui_pref），不存 localStorage
import { reactive } from 'vue'

import { getPaginationPref, updatePaginationPref } from '@/admin/libs/http_api.js'
import {
  DEFAULT_PAGE_SIZE,
  DEFAULT_PAGE_SIZES,
  MAX_PAGE_SIZE,
  MIN_PAGE_SIZE,
  normalizePageSizes,
  reconcilePaginationPrefs,
  resolveSupportedPageSize,
} from './page_pref_model.js'

export {
  DEFAULT_PAGE_SIZE,
  DEFAULT_PAGE_SIZES,
  MAX_PAGE_SIZE,
  MIN_PAGE_SIZE,
  normalizePageSizes,
  reconcilePaginationPrefs,
  resolveSupportedPageSize,
}

// 系统配置的挡位列表（登录后由 loadPaginationPref 覆盖），reactive 数组供模板直接绑定 :page-sizes
export const pageSizes = reactive([...DEFAULT_PAGE_SIZES])

// {位置key: pageSize} 登录用户偏好
const prefMap = reactive({})

// 登录后拉取（permission.js 调用），失败打印堆栈后继续，不阻塞登录
// 按当前用户全量替换：先清旧账号状态——同一 SPA 会话内登出换号不刷新页面，增量覆盖会把上一账号的旧 key 串给下一账号
export const loadPaginationPref = async () => {
  Object.keys(prefMap).forEach((key) => delete prefMap[key])
  pageSizes.splice(0, pageSizes.length, ...DEFAULT_PAGE_SIZES)
  const res = await getPaginationPref()
  if (!res) return
  const payload = res.data ?? res
  const nextSizes = normalizePageSizes(payload.pageSizes)
  pageSizes.splice(0, pageSizes.length, ...nextSizes)
  if (payload.pagination) {
    const { normalized, corrections } = reconcilePaginationPrefs(payload.pagination, nextSizes)
    Object.assign(prefMap, normalized)
    // 超出支持范围的旧偏好显式回写纠正，避免前端分页器与后端上限脱节
    corrections.forEach(({ key, size }) => {
      updatePaginationPref({ key, size })
    })
  }
}

// 页面初始化 pageSize：有记忆用记忆（并按支持挡位显式纠正超范围值），否则用页面默认值
export const initPageSize = (key, fallback, allowedSizes = pageSizes) => {
  const hasStored = Object.hasOwn(prefMap, key)
  const resolved = resolveSupportedPageSize(hasStored ? prefMap[key] : fallback, allowedSizes, fallback)
  if (hasStored && prefMap[key] !== resolved) {
    prefMap[key] = resolved
    updatePaginationPref({ key, size: resolved })
  }
  return resolved
}

// 用户切换挡位后保存（非关键写入，不 await）
export const savePageSize = (key, size, allowedSizes = pageSizes) => {
  const normalized = resolveSupportedPageSize(size, allowedSizes, allowedSizes[0])
  if (prefMap[key] === normalized) return
  prefMap[key] = normalized
  updatePaginationPref({ key, size: normalized })
}

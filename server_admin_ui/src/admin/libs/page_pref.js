// src/utils/page_pref.js
// 分页挡位配置 + 按位置记忆 pageSize
// [人工决策-2026-06-11 17:31:00] 挡位全集 10~1000，实际显示哪些挡位由系统配置 pagination_page_sizes_admin 控制；
// 各分页位置一个唯一 key（如 system:user），用户切换挡位后按 key 记忆；
// 本项目纯管理后台始终登录态，记忆存 DB（sys_ui_pref），不存 localStorage
import { reactive } from 'vue'

import { getPaginationPref, updatePaginationPref } from '@/admin/libs/http_api.js'

export const DEFAULT_PAGE_SIZES = [10, 20, 30, 50, 100, 200, 300, 500, 1000]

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
  if (payload.pageSizes) pageSizes.splice(0, pageSizes.length, ...payload.pageSizes)
  if (payload.pagination) Object.assign(prefMap, payload.pagination)
}

// 页面初始化 pageSize：有记忆用记忆，否则用页面默认值
export const initPageSize = (key, fallback) => prefMap[key] ?? fallback

// 用户切换挡位后保存（非关键写入，不 await）
export const savePageSize = (key, size) => {
  if (prefMap[key] === size) return
  prefMap[key] = size
  updatePaginationPref({ key, size })
}

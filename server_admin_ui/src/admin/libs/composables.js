// src/utils/composables.js
import { ref, unref, watch, onMounted, onUnmounted, onActivated } from 'vue'

import { MOBILE_WIDTH } from '@/admin/store/modules/app.js'
import { measureTableAvailableHeight, tableViewportAncestors } from '@/shared/libs/table_viewport.js'

// 表格高度跟随最近受限滚动容器，预留 bottomReserve（底部操作/留白）。
// 替代手拍 calc(100vh - Npx) 常量——工具栏换行、嵌套子 tab 外壳都会让常量失准
// 用法：const tableRef = ref(null); const tableMaxHeight = useTableMaxHeight(tableRef)
//       <el-table ref="tableRef" :max-height="tableMaxHeight">
export const useTableMaxHeight = (tableRef, bottomReserve = 76) => {
  const tableMaxHeight = ref(undefined)
  let frame = null
  let resizeObserver = null
  let intersectionObserver = null
  let observedAncestors = []

  const measure = () => {
    const el = tableRef.value?.$el ?? tableRef.value
    // 隐藏中（如非激活子 tab 的 v-show 面板）不测量，保留上次值
    if (!el || !el.getBoundingClientRect || el.offsetParent === null) return
    const dialogBody = el.closest('.el-dialog__body, .el-drawer__body')
    if (!dialogBody && window.innerWidth < MOBILE_WIDTH) {
      tableMaxHeight.value = Math.round(window.innerHeight * .8)
      return
    }
    if (dialogBody) {
      const top = el.getBoundingClientRect().top + dialogBody.scrollTop
      const footer = dialogBody.parentElement.querySelector(':scope > .el-dialog__footer')
      const pagination = el.parentElement.querySelector(':scope > .pagination-container')
      const reserved = (footer?.getBoundingClientRect().height ?? 0) + (pagination?.getBoundingClientRect().height ?? 0) + 24
      // body 尚未撑满时用弹窗允许的底边, 不用当前短内容的 bottom。
      const dialog = dialogBody.parentElement
      const dialogBounds = dialog.getBoundingClientRect()
      const dialogBottom = dialog.classList.contains('el-dialog')
        ? dialogBounds.top + parseFloat(getComputedStyle(dialog).maxHeight)
        : dialogBounds.bottom
      const dialogAvailable = Math.max(0, Math.floor(Math.min(window.innerHeight, dialogBottom) - top - reserved))
      tableMaxHeight.value = Math.min(dialogAvailable, measureTableAvailableHeight(el, 0))
    } else {
      tableMaxHeight.value = measureTableAvailableHeight(el, unref(bottomReserve))
    }
  }
  const schedule = () => {
    if (frame) return
    frame = requestAnimationFrame(() => {
      frame = null
      measure()
    })
  }

  const observeAncestors = () => {
    observedAncestors.forEach(element => resizeObserver?.unobserve(element))
    const el = tableRef.value?.$el ?? tableRef.value
    const ancestors = tableViewportAncestors(el)
    const elements = new Set(ancestors)
    let child = el
    // 固定容器内工具栏换行只改变表格位置，不改变祖先尺寸。
    for (const ancestor of ancestors) {
      for (const sibling of ancestor.children) if (sibling !== child) elements.add(sibling)
      child = ancestor
    }
    observedAncestors = [...elements]
    observedAncestors.forEach(element => resizeObserver?.observe(element))
  }

  // 初次挂载时隐藏的表格（非激活子 tab 面板）被 measure 跳过且切换不一定触发 body resize，靠元素自身可见性变化补测
  const bindVisibilityObserver = () => {
    if (intersectionObserver) {
      intersectionObserver.disconnect()
      intersectionObserver = null
    }
    const el = tableRef.value?.$el ?? tableRef.value
    if (!(el instanceof Element)) return
    intersectionObserver = new IntersectionObserver((entries) => {
      if (entries.some((entry) => entry.isIntersecting)) schedule()
    })
    intersectionObserver.observe(el)
  }

  onMounted(() => {
    bindVisibilityObserver()
    measure()
    window.addEventListener('resize', schedule, { passive: true })
    // body 尺寸变化覆盖工具栏换行/批量操作条出现/子 tab 切换等布局位移
    resizeObserver = new ResizeObserver(schedule)
    resizeObserver.observe(document.body)
    observeAncestors()
  })
  // v-if/懒加载场景下表格元素晚于 mounted 出现，ref 变化时重绑可见性观察并补测
  watch(tableRef, () => {
    bindVisibilityObserver()
    observeAncestors()
    schedule()
  })
  onActivated(schedule)
  onUnmounted(() => {
    window.removeEventListener('resize', schedule)
    if (resizeObserver) resizeObserver.disconnect()
    if (intersectionObserver) intersectionObserver.disconnect()
    if (frame) cancelAnimationFrame(frame)
  })
  return tableMaxHeight
}

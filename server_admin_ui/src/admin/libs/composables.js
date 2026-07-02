// src/utils/composables.js
import { ref, watch, onMounted, onUnmounted } from 'vue'

// 表格 max-height 动态测量：按表格实际顶部位置算到视口底，预留 bottomReserve（分页/底边距）
// 替代手拍 calc(100vh - Npx) 常量——工具栏换行、嵌套子 tab 外壳都会让常量失准
// 用法：const tableRef = ref(null); const tableMaxHeight = useTableMaxHeight(tableRef)
//       <el-table ref="tableRef" :max-height="tableMaxHeight">
export const useTableMaxHeight = (tableRef, bottomReserve = 76) => {
  const tableMaxHeight = ref(undefined)
  let frame = null
  let resizeObserver = null
  let intersectionObserver = null

  const measure = () => {
    const el = tableRef.value?.$el ?? tableRef.value
    // 隐藏中（如非激活子 tab 的 v-show 面板）不测量，保留上次值
    if (!el || !el.getBoundingClientRect || el.offsetParent === null) return
    const top = el.getBoundingClientRect().top
    tableMaxHeight.value = Math.max(Math.round(window.innerHeight - top - bottomReserve), 200)
  }
  const schedule = () => {
    if (frame) return
    frame = requestAnimationFrame(() => {
      frame = null
      measure()
    })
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
  })
  // v-if/懒加载场景下表格元素晚于 mounted 出现，ref 变化时重绑可见性观察并补测
  watch(tableRef, () => {
    bindVisibilityObserver()
    schedule()
  })
  onUnmounted(() => {
    window.removeEventListener('resize', schedule)
    if (resizeObserver) resizeObserver.disconnect()
    if (intersectionObserver) intersectionObserver.disconnect()
    if (frame) cancelAnimationFrame(frame)
  })
  return tableMaxHeight
}

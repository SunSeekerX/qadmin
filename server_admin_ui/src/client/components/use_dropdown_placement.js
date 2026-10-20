import { ref, watch, nextTick, onUnmounted } from 'vue'

import { useDisplaySettings } from '@/client/theme/display.js'

// 下拉菜单按 trigger 真实可用空间双轴定位:上下(placeUp+限高) + 左右(alignLeft+限宽),任何位置都不越界
// open 为 true 期间监听 resize/scroll 重算;拖动整坞会被菜单的"点外 pointerdown 关闭"截断,不会带着旧定位移动
/** @param {import('vue').Ref<boolean>} open @param {import('vue').Ref<Element|null>} triggerRef */
export const useDropdownPlacement = (open, triggerRef) => {
  const { displayRevision } = useDisplaySettings()
  const placeUp = ref(false)
  const maxHeight = ref(0)
  const alignLeft = ref(false)
  const maxWidth = ref(0)
  const fixedPosition = ref({})
  let triggerObserver = null

  // 底部 Dock 占用的顶边 Y, 避免主题/语言菜单盖住「其他」底部坞
  // 含 trigger 的坞自身必须排除: 否则 usableBottom=坞顶, 按钮下方空间恒为负, 坞贴顶时 maxHeight≈0
  const dockTopY = (triggerEl) => {
    let top = window.innerHeight
    const nodes = document.querySelectorAll('.client-bottom-dock, .admin-bottom-dock, .floating-dock-shell')
    const triggerRect = triggerEl?.getBoundingClientRect?.()
    const hMargin = 8
    for (const node of nodes) {
      if (triggerEl && node.contains(triggerEl)) continue
      const rect = node.getBoundingClientRect()
      if (rect.width <= 0 || rect.height <= 0) continue
      // 仅把与 trigger 横向有交集的坞当作底部障碍, 对侧坞忽略
      if (triggerRect) {
        const intersectsX = rect.right + hMargin > triggerRect.left && rect.left - hMargin < triggerRect.right
        if (!intersectsX) continue
      }
      top = Math.min(top, rect.top)
    }
    return top
  }

  const measure = () => {
    const el = triggerRef.value
    if (!el) return
    const rect = el.getBoundingClientRect()
    const margin = 8
    const dockContent = el.closest('.floating-dock-shell__content')
    if (dockContent) {
      const visibleRect = dockContent.getBoundingClientRect()
      if (
        rect.bottom <= visibleRect.top ||
        rect.top >= visibleRect.bottom ||
        rect.right <= visibleRect.left ||
        rect.left >= visibleRect.right
      ) {
        open.value = false
        return
      }
    }
    const dockTop = dockTopY(el)
    // 可用底边: 视口底与(其他) Dock 顶取更靠上者
    const usableBottom = Math.min(window.innerHeight, dockTop) - margin
    const below = usableBottom - rect.bottom - margin
    const above = rect.top - 2 * margin
    placeUp.value = below < above
    maxHeight.value = Math.max(0, Math.floor(placeUp.value ? above : Math.max(below, 0)))
    // 横向:right-0 从右边缘向左展开(用左侧空间),left-0 从左边缘向右展开(用右侧空间),选空间大的一侧并限宽
    const leftEdge = Math.min(Math.max(margin, rect.left), window.innerWidth - margin)
    const rightEdge = Math.min(Math.max(margin, rect.right), window.innerWidth - margin)
    const leftRoom = rightEdge - margin
    const rightRoom = window.innerWidth - leftEdge - margin
    alignLeft.value = rightRoom > leftRoom
    maxWidth.value = Math.max(0, Math.floor(alignLeft.value ? rightRoom : leftRoom))
    fixedPosition.value = {
      position: 'fixed',
      top: placeUp.value ? 'auto' : `${rect.bottom + margin}px`,
      bottom: placeUp.value ? `${window.innerHeight - rect.top + margin}px` : 'auto',
      left: alignLeft.value ? `${leftEdge}px` : 'auto',
      right: alignLeft.value ? 'auto' : `${window.innerWidth - rightEdge}px`,
    }
  }

  const onViewportChange = () => {
    if (open.value) measure()
  }

  watch(displayRevision, () => nextTick(onViewportChange), { flush: 'post' })

  watch(open, (v) => {
    triggerObserver?.disconnect()
    if (v) {
      if (typeof ResizeObserver !== 'undefined' && triggerRef.value) {
        triggerObserver = new ResizeObserver(() => nextTick(onViewportChange))
        triggerObserver.observe(triggerRef.value)
        const dock = triggerRef.value.closest('.floating-dock-shell')
        if (dock) triggerObserver.observe(dock)
      }
      window.addEventListener('resize', onViewportChange, { passive: true })
      window.addEventListener('scroll', onViewportChange, { passive: true, capture: true })
    } else {
      window.removeEventListener('resize', onViewportChange)
      window.removeEventListener('scroll', onViewportChange, true)
    }
  })

  onUnmounted(() => {
    triggerObserver?.disconnect()
    window.removeEventListener('resize', onViewportChange)
    window.removeEventListener('scroll', onViewportChange, true)
  })

  return { placeUp, maxHeight, alignLeft, maxWidth, fixedPosition, measure }
}

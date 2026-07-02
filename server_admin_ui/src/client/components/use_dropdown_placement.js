import { ref, watch, onUnmounted } from 'vue'

// 下拉菜单按 trigger 真实可用空间双轴定位：上下(placeUp+限高) + 左右(alignLeft+限宽)，任何位置都不越界
// open 为 true 期间监听 resize/scroll 重算；拖动整坞会被菜单的「点外 pointerdown 关闭」截断，不会带着旧定位移动
/** @param {import('vue').Ref<boolean>} open @param {import('vue').Ref<Element|null>} triggerRef */
export const useDropdownPlacement = (open, triggerRef) => {
  const placeUp = ref(false)
  const maxHeight = ref(0)
  const alignLeft = ref(false)
  const maxWidth = ref(0)

  const measure = () => {
    const el = triggerRef.value
    if (!el) return
    const rect = el.getBoundingClientRect()
    const margin = 8
    // 纵向：下方空间不够就向上开，max-height 限到所选方向的可用空间
    const below = window.innerHeight - rect.bottom - margin
    const above = rect.top - margin
    placeUp.value = below < above
    maxHeight.value = Math.max(0, Math.floor(placeUp.value ? above : below))
    // 横向：right-0 从右边缘向左展开(用左侧空间)，left-0 从左边缘向右展开(用右侧空间)，选空间大的一侧并限宽
    const leftRoom = rect.right - margin
    const rightRoom = window.innerWidth - rect.left - margin
    alignLeft.value = rightRoom > leftRoom
    maxWidth.value = Math.max(0, Math.floor(alignLeft.value ? rightRoom : leftRoom))
  }

  const onViewportChange = () => { if (open.value) measure() }

  watch(open, (v) => {
    if (v) {
      window.addEventListener('resize', onViewportChange, { passive: true })
      window.addEventListener('scroll', onViewportChange, { passive: true, capture: true })
    } else {
      window.removeEventListener('resize', onViewportChange)
      window.removeEventListener('scroll', onViewportChange, true)
    }
  })

  onUnmounted(() => {
    window.removeEventListener('resize', onViewportChange)
    window.removeEventListener('scroll', onViewportChange, true)
  })

  return { placeUp, maxHeight, alignLeft, maxWidth, measure }
}

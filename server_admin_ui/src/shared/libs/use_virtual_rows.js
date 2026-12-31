import { computed, onBeforeUnmount, onMounted, ref, unref, watch } from 'vue'
import { defaultRangeExtractor, useVirtualizer } from '@tanstack/vue-virtual'

let nextScope = 0

export const useVirtualRows = ({ rows, scroller, root = scroller, getRowKey, headerHeight = 0, estimateSize = () => 80, overscan = 2, activeKey = ref(null) }) => {
  const scope = `virtual-rows-${++nextScope}`
  const keys = computed(() => unref(rows).map(getRowKey))
  const indexes = computed(() => new Map(keys.value.map((key, index) => [key, index])))
  const domKeys = computed(() => new Map(keys.value.map(key => [`${typeof key}:${String(key)}`, key])))
  const virtualizer = useVirtualizer(computed(() => {
    const element = unref(scroller)
    const margin = unref(headerHeight)
    const activeIndex = indexes.value.get(activeKey.value)
    return {
      count: keys.value.length,
      getScrollElement: () => element,
      getItemKey: index => keys.value[index],
      useAnimationFrameWithResizeObserver: true,
      estimateSize,
      overscan,
      scrollMargin: margin,
      scrollPaddingStart: margin,
      rangeExtractor: range => {
        const visible = defaultRangeExtractor(range)
        const focusedIndex = indexes.value.get(activeKey.value) ?? activeIndex
        return focusedIndex === undefined || visible.includes(focusedIndex) ? visible : [...visible, focusedIndex].sort((a, b) => a - b)
      },
    }
  }))
  const virtualRows = computed(() => {
    let previousEnd = unref(headerHeight)
    return virtualizer.value.getVirtualItems().map(item => {
      const gap = Math.max(0, item.start - previousEnd)
      previousEnd = item.end
      return { ...item, gap, domKey: `${typeof item.key}:${String(item.key)}` }
    })
  })
  const totalSize = computed(() => virtualizer.value.getTotalSize())
  const endGap = computed(() => {
    const last = virtualRows.value.at(-1)
    return Math.max(0, totalSize.value - (last ? last.end - unref(headerHeight) : 0))
  })
  const rowAttrs = item => ({ 'data-index': item.index, 'data-virtual-scope': scope, 'data-virtual-key': item.domKey })
  const measureElement = element => virtualizer.value.measureElement(element)
  const scrollToIndex = (index, options) => virtualizer.value.scrollToIndex(index, options)
  const scrollToOffset = (offset, options) => virtualizer.value.scrollToOffset(offset, options)
  const isScrollbarPointerDown = event => {
    if (event.type !== 'pointerdown') return false
    const scrollEl = unref(scroller)
    if (!scrollEl || scrollEl.clientWidth <= 0 || scrollEl.clientHeight <= 0) return false
    const hasVScroll = (scrollEl.offsetWidth || 0) > scrollEl.clientWidth
    const hasHScroll = (scrollEl.offsetHeight || 0) > scrollEl.clientHeight
    if (!hasVScroll && !hasHScroll) return false
    if (typeof event.clientX !== 'number' || typeof event.clientY !== 'number') return false
    const rect = scrollEl.getBoundingClientRect?.()
    if (!rect || (rect.width <= 0 && rect.height <= 0)) return false
    const insideBox = event.clientX >= rect.left && event.clientX <= rect.right && event.clientY >= rect.top && event.clientY <= rect.bottom
    if (!insideBox) return false
    const scaleX = scrollEl.offsetWidth > 0 ? rect.width / scrollEl.offsetWidth : 1
    const scaleY = scrollEl.offsetHeight > 0 ? rect.height / scrollEl.offsetHeight : 1
    const x = (event.clientX - rect.left) / (scaleX || 1) - (scrollEl.clientLeft || 0)
    const y = (event.clientY - rect.top) / (scaleY || 1) - (scrollEl.clientTop || 0)
    return (hasVScroll && (x < 0 || x >= scrollEl.clientWidth)) || (hasHScroll && (y < 0 || y >= scrollEl.clientHeight))
  }
  const retainFocusedRow = event => {
    const row = event.target?.closest?.(`[data-virtual-scope="${scope}"]`)
    if (row) {
      activeKey.value = domKeys.value.get(row.dataset.virtualKey) ?? null
      return
    }
    if (isScrollbarPointerDown(event)) return
    activeKey.value = null
  }
  let listeningRoot
  const bindRoot = element => {
    if (element === listeningRoot) return
    listeningRoot?.removeEventListener('focusin', retainFocusedRow, true)
    listeningRoot?.removeEventListener('pointerdown', retainFocusedRow, true)
    listeningRoot = element
    element?.addEventListener('focusin', retainFocusedRow, true)
    element?.addEventListener('pointerdown', retainFocusedRow, true)
  }
  const stopRoot = watch(() => unref(root), bindRoot, { flush: 'post' })
  onMounted(() => bindRoot(unref(root)))
  watch(indexes, value => {
    if (activeKey.value !== null && !value.has(activeKey.value)) activeKey.value = null
  })
  onBeforeUnmount(() => {
    stopRoot()
    bindRoot(null)
  })
  return { virtualRows, endGap, totalSize, measureElement, rowAttrs, scrollToIndex, scrollToOffset, activeKey, virtualizer }
}

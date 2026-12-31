<template>
  <div ref="scroller" class="virtual-native-scroll virtual-table-watermarked" :style="scrollStyle" :aria-label="label">
    <table :style="{ width: `${tableWidth}px` }" :aria-rowcount="data.length + 1">
      <colgroup><col v-for="(width, index) in widths" :key="index" :style="{ width: `${width}px` }" /></colgroup>
      <thead ref="header"><slot name="header" /><slot name="summary" /></thead>
      <template v-for="item in virtualRows" :key="item.key">
        <tbody v-if="item.gap > 0" class="virtual-native-spacer" aria-hidden="true"><tr><td :colspan="widths.length" :style="{ height: `${item.gap}px` }" /></tr></tbody>
        <tbody :ref="measureElement" v-bind="rowAttrs(item)" :data-row-id="item.key"><slot :row="data[item.index]" :index="item.index" /></tbody>
      </template>
      <tbody v-if="endGap > 0" class="virtual-native-spacer" aria-hidden="true"><tr><td :colspan="widths.length" :style="{ height: `${endGap}px` }" /></tr></tbody>
    </table>
  </div>
</template>

<script setup>
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'

import { useVirtualRows } from '@/shared/libs/use_virtual_rows.js'
import { measureTableAvailableHeight, tableViewportAncestors } from '@/shared/libs/table_viewport.js'
import '@/shared/styles/virtual_table.css'

// Theme-neutral data tables also serve the standalone diagnostics application.
// Its rows deliberately do not create performance observations of their own.
const props = defineProps({
  data: { type: Array, required: true },
  rowKey: { type: [String, Function], required: true },
  widths: { type: Array, required: true },
  maxHeight: { type: Number, default: 240 },
  estimateRowHeight: { type: Number, default: 36 },
  label: String,
})
const scroller = ref(null)
const header = ref(null)
const headerHeight = ref(32)
const scrollbarWidth = ref(0)
const availableHeight = ref(props.maxHeight)
const rows = computed(() => props.data)
const getRowKey = (row, index) => typeof props.rowKey === 'function' ? props.rowKey(row, index) : row[props.rowKey]
const { virtualRows, endGap, totalSize, measureElement, rowAttrs } = useVirtualRows({ rows, scroller, getRowKey, headerHeight, estimateSize: () => props.estimateRowHeight })
const tableWidth = computed(() => props.widths.reduce((sum, width) => sum + width, 0))
const scrollStyle = computed(() => ({ width: `${tableWidth.value + scrollbarWidth.value}px`, height: `${Math.min(props.maxHeight, availableHeight.value, totalSize.value + headerHeight.value + 16)}px` }))
let observer, frame
const measureLayout = () => {
  frame = null
  if (!scroller.value || !header.value) return
  headerHeight.value = header.value.getBoundingClientRect().height
  availableHeight.value = measureTableAvailableHeight(scroller.value, 0)
  const nextSbW = Math.max(0, scroller.value.offsetWidth - scroller.value.clientWidth)
  if (nextSbW !== scrollbarWidth.value) scrollbarWidth.value = nextSbW
}
const scheduleLayout = () => { if (frame == null) frame = requestAnimationFrame(measureLayout) }
onMounted(() => {
  observer = new ResizeObserver(scheduleLayout)
  observer.observe(header.value)
  for (const ancestor of tableViewportAncestors(scroller.value)) {
    observer.observe(ancestor)
    for (const sibling of ancestor.children) if (!sibling.contains(scroller.value)) observer.observe(sibling)
  }
  window.addEventListener('resize', scheduleLayout)
  measureLayout()
})
onBeforeUnmount(() => {
  observer?.disconnect()
  if (frame != null) cancelAnimationFrame(frame)
  window.removeEventListener('resize', scheduleLayout)
})
</script>

<style scoped>
.virtual-native-scroll { max-width: 100%; min-height: 0; overflow: auto; overflow-anchor: none; }
table { border-collapse: separate; border-spacing: 0; table-layout: fixed; font: inherit; }
thead { position: sticky; top: 0; z-index: 1; }
.virtual-native-spacer td { padding: 0 !important; border: 0 !important; line-height: 0 !important; }
</style>

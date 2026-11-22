<template>
  <div ref="panelRoot" class="perf-diagnostics" :style="panelStyle">
    <button v-if="!opened" type="button" class="perf-open" @click="open">性能诊断</button>
    <section v-else class="perf-panel" aria-label="开发性能诊断">
      <header class="perf-toolbar">
        <strong class="perf-drag-handle" title="拖动标题移动窗口" @pointerdown="startDrag" @pointermove="moveDrag" @pointerup="stopDrag" @pointercancel="stopDrag" @lostpointercapture="stopDrag">开发性能诊断</strong>
        <button type="button" @click="scan">统计 DOM</button>
        <button type="button" @click="flush">发送队列</button>
        <button type="button" @click="close">关闭诊断</button>
      </header>
      <div class="perf-scroll">
        <p class="perf-path">{{ state.route }}</p>
        <div class="perf-values">
          <span>组件 {{ state.totalComponents ?? '未采集' }}</span>
          <span>更新 {{ state.totalUpdates }}</span>
          <span>DOM {{ state.domNodes ?? '点击统计' }}{{ state.domTruncated ? '+' : '' }}</span>
          <span>分页 {{ state.pageSize || '未指定' }}</span>
          <span>基础采样 {{ Math.round(state.sampleRate * 100) }}% / {{ state.sampled ? '本会话入样' : '本会话未入样' }}</span>
          <span>队列 {{ state.queueSize }} / 已发 {{ state.sent }} / 丢弃 {{ state.dropped }}</span>
          <span>发送失败 {{ state.transportFailures }}</span>
        </div>
        <p>环境 {{ state.environment }} · {{ state.app }} · 版本 {{ state.release }}</p>
        <p>浏览器支持：{{ state.capabilities.join('、') || '没有可用的性能观察条目' }}</p>
        <p>组件耗时包含子树工作，不代表独占 CPU；DOM 为手动快照。诊断开启会有额外开销。</p>
        <VirtualNativeTable class="perf-virtual-table" :data="state.components" row-key="name" :widths="[220, 72, 72, 110, 260]" :max-height="192" label="组件性能">
          <template #header><tr><th>组件</th><th>实例</th><th>更新</th><th>最长更新 ms</th><th>最近触发</th></tr></template>
          <template #default="{ row }"><tr><td :title="row.name">{{ row.name }}</td><td>{{ row.instances }}</td><td>{{ row.updates }}</td><td>{{ format(row.maxUpdateMs) }}</td><td :title="row.reason">{{ row.reason || '—' }}</td></tr></template>
        </VirtualNativeTable>
        <p>最近 {{ state.recent.length }} 条性能事件（长任务、长帧和显式操作；不是完整错误日志）</p>
        <VirtualNativeTable class="perf-virtual-table" :data="recent" row-key="id" :widths="[280, 120, 120, 280]" :max-height="192" label="最近性能事件">
          <template #header><tr><th>指标 / 操作</th><th>数值</th><th>采样类别</th><th>页面</th></tr></template>
          <template #default="{ row }"><tr><td :title="row.action">{{ row.metric }} {{ row.action }}</td><td>{{ format(row.value) }}{{ row.metric === 'CLS' ? '' : ' ms' }}</td><td>{{ row.sampleClass === 'baseline' ? '基础样本' : '诊断样本' }}</td><td :title="row.route">{{ row.route }}</td></tr></template>
        </VirtualNativeTable>
      </div>
    </section>
  </div>
</template>

<script setup>
import { computed, nextTick, onBeforeUnmount, onMounted, ref, shallowRef } from 'vue'

import VirtualNativeTable from '@/shared/components/virtual_native_table.vue'

const props = defineProps({ sdk: { type: Object, required: true }, adapter: { type: Object, required: true } })
const opened = ref(false)
const panelRoot = ref(null)
const position = ref(null)
const panelStyle = computed(() => opened.value && position.value ? { left: `${position.value.x}px`, top: `${position.value.y}px`, right: 'auto', bottom: 'auto' } : undefined)
let drag = null
const placePanel = (x, y) => {
  const bounds = panelRoot.value.getBoundingClientRect()
  position.value = { x: Math.max(12, Math.min(x, innerWidth - bounds.width - 12)), y: Math.max(12, Math.min(y, innerHeight - bounds.height - 12)) }
}
const keepInViewport = () => {
  if (opened.value && position.value) placePanel(position.value.x, position.value.y)
}
const startDrag = (event) => {
  if (!event.isPrimary || event.button !== 0) return
  const bounds = panelRoot.value.getBoundingClientRect()
  drag = { id: event.pointerId, x: event.clientX - bounds.left, y: event.clientY - bounds.top }
  event.currentTarget.setPointerCapture(event.pointerId)
  event.preventDefault()
}
const moveDrag = (event) => {
  if (drag?.id === event.pointerId) placePanel(event.clientX - drag.x, event.clientY - drag.y)
}
const stopDrag = () => { drag = null }
const state = shallowRef(props.sdk.snapshot())
const recent = computed(() => state.value.recent.slice().reverse())
let unsubscribe = null
const format = value => Number(value ?? 0).toFixed(2)
const open = () => {
  props.adapter.setDebug(true)
  state.value = props.sdk.snapshot()
  unsubscribe = props.sdk.subscribe(snapshot => { state.value = snapshot })
  opened.value = true
  void nextTick(keepInViewport)
}
const close = () => {
  stopDrag()
  unsubscribe?.()
  unsubscribe = null
  props.adapter.setDebug(false)
  opened.value = false
}
const scan = () => props.adapter.measureDom()
const flush = () => { void props.sdk.flush() }
onMounted(() => window.addEventListener('resize', keepInViewport))
onBeforeUnmount(() => { window.removeEventListener('resize', keepInViewport); close() })
</script>

<style scoped>
/* Standalone tooling root is shared by admin and client, outside their theme/provider trees. */
.perf-diagnostics { position: fixed; z-index: 2147483000; right: 12px; bottom: 12px; color: #e5e7eb; font: 14px/1.5 system-ui, sans-serif; }
.perf-diagnostics button { appearance: none; background: #1e293b; color: #f8fafc; border: 1px solid #64748b; border-radius: 5px; padding: 4px 8px; font: inherit; cursor: pointer; }
.perf-panel { box-sizing: border-box; width: min(900px, calc(100vw - 24px)); height: min(560px, calc(100dvh - 24px)); background: #0f172a; border: 1px solid #64748b; border-radius: 8px; display: flex; flex-direction: column; box-shadow: 0 8px 30px #0006; }
.perf-toolbar { display: flex; flex-wrap: wrap; align-items: center; gap: 4px; padding: 8px; border-bottom: 1px solid #475569; flex-shrink: 0; }
.perf-toolbar strong { margin-right: auto; }
.perf-drag-handle { cursor: move; touch-action: none; user-select: none; }
.perf-scroll { overflow: auto; min-height: 0; padding: 8px; }
.perf-scroll p { margin: 6px 0; overflow-wrap: anywhere; color: #cbd5e1; }
.perf-values { display: flex; flex-wrap: wrap; gap: 4px 16px; }
.perf-path { font-family: monospace; }
.perf-virtual-table :deep(table) { color: inherit; }
th, td { text-align: left; padding: 4px; border-bottom: 1px solid #334155; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
th { position: sticky; top: 0; background: #1e293b; }
</style>

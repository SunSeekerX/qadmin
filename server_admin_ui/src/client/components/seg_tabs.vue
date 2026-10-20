<template>
  <!-- 分段 tab 轨道: 整条套浅背景, 选中项凸起成 pill, 与离散操作按钮明确区分 -->
  <!-- 三态互斥: block=块级等宽铺满; scroll=单行横向滚动(标签多的主导航); 默认=收缩到内容宽,超宽换行 -->
  <!-- 默认/scroll 用 inline-flex 使轨道紧贴 tab(不占满整行); 仅 block 用块级 flex 铺满 -->
  <!-- 选中态用绝对定位滑动 pill(macOS segmented control), 按钮本身只改文字色 -->
  <div
    ref="trackRef"
    role="group"
    class="seg-tabs-track relative items-center gap-1 p-1 rounded-xl t-item-bg lg:gap-1.5 lg:p-1.5"
    :class="
      block
        ? 'flex w-full'
        : scroll
          ? 'inline-flex flex-nowrap overflow-x-auto max-w-full min-w-0'
          : 'inline-flex flex-wrap max-w-full'
    "
  >
    <div
      class="seg-tabs-pill absolute z-0 pointer-events-none rounded-lg"
      :class="[pill.ready ? 'is-ready' : '', pill.color ? '' : 't-btn-active']"
      :style="pillStyle"
      aria-hidden="true"
    />
    <template v-for="(tab, i) in tabs" :key="tab.key">
      <!-- 业务域组边界: 竖分隔线 + 可选组标签 -->
      <template v-if="i > 0 && tab.group && tab.group !== tabs[i - 1].group">
        <div
          class="self-center h-4 w-px shrink-0 mx-0.5 relative z-[1]"
          :style="{ background: 'var(--glass-border)' }"
        ></div>
        <span
          v-if="tab.groupLabelKey"
          class="self-center text-sm lg:text-base t-text-muted whitespace-nowrap shrink-0 px-0.5 relative z-[1]"
        >
          {{ t(tab.groupLabelKey) }}
        </span>
      </template>
      <button
        type="button"
        :ref="(el) => setBtnRef(tab.key, el)"
        :disabled="tab.disabled"
        :aria-pressed="modelValue === tab.key"
        :title="tab.title"
        class="relative z-[1] inline-flex items-center justify-center gap-1.5 lg:gap-2 px-3 lg:px-5 py-1.5 lg:py-2.5 rounded-lg text-sm lg:text-base border-none whitespace-nowrap bg-transparent"
        :class="[
          tab.color
            ? modelValue === tab.key
              ? 'font-medium'
              : 't-text-secondary'
            : modelValue === tab.key
              ? 't-text font-medium'
              : 't-text-secondary hover:t-text',
          tab.disabled ? 'opacity-40 cursor-not-allowed' : 'cursor-pointer',
          block ? 'flex-1' : '',
          scroll ? 'shrink-0' : '',
        ]"
        :style="tabChipStyle(tab, modelValue === tab.key)"
        @click="!tab.disabled && select(tab.key)"
      >
        <!-- 具名插槽 tab 可自定义内容(圆点/计数等); 默认走 icon + 文案 -->
        <slot name="tab" :tab="tab" :active="modelValue === tab.key">
          <Icon v-if="tab.icon" :icon="tab.icon" class="w-3.5 h-3.5 lg:w-4 lg:h-4" />
          {{ tab.labelKey ? t(tab.labelKey) : tab.label }}
        </slot>
      </button>
    </template>
  </div>
</template>

<script setup>
import { computed, nextTick, onBeforeUnmount, onMounted, reactive, ref, watch } from 'vue'
import { useI18n } from 'vue-i18n'
import { Icon } from '@iconify/vue'

import { useDisplaySettings } from '@/client/theme/display.js'

const { t, locale } = useI18n()
const { reducedMotion } = useDisplaySettings()

// tabs: [{ key, labelKey?, label?, icon?, disabled?, title?, group?, groupLabelKey?, color? }]
// labelKey 走 i18n, label 直出; group 变化处画分隔线; disabled+title 做禁用态+tooltip
const props = defineProps({
  modelValue: { type: [String, Number], default: '' },
  tabs: { type: Array, default: () => [] },
  block: { type: Boolean, default: false },
  scroll: { type: Boolean, default: false },
})

const emit = defineEmits(['update:modelValue', 'change'])

const trackRef = ref(null)
const btnRefs = new Map()
const pill = reactive({
  x: 0,
  y: 0,
  w: 0,
  h: 0,
  color: '',
  ready: false,
})

const pillStyle = computed(() => ({
  transform: `translate(${pill.x}px, ${pill.y}px)`,
  width: `${pill.w}px`,
  height: `${pill.h}px`,
  opacity: pill.ready && pill.w > 0 ? 1 : 0,
  ...(pill.color ? { backgroundColor: pill.color, boxShadow: 'none' } : null),
}))

const setBtnRef = (key, el) => {
  if (el) {
    btnRefs.set(key, el)
    resizeOb?.observe(el)
  } else {
    const prev = btnRefs.get(key)
    if (prev) resizeOb?.unobserve(prev)
    btnRefs.delete(key)
  }
}

// 有 tab.color 时走协议芯片: 选中底色交给滑动 pill, 按钮只留字色; 未选仍半透明底+彩色字
const tabChipStyle = (tab, active) => {
  if (!tab.color) return undefined
  const c = tab.color
  return active ? { color: '#fff' } : { backgroundColor: `${c}22`, color: c }
}

// 用 offset* 量布局盒: 不受祖先 page/tab-pane scale/transform 影响(getBoundingClientRect 会吃到缩放,
// 写回未缩放的 width/translate 会让 pill 偏小/错位, 且父级动画结束不触发 ResizeObserver)
const syncPill = () => {
  const track = trackRef.value
  const btn = btnRefs.get(props.modelValue)
  if (!track || !btn) {
    pill.w = 0
    pill.h = 0
    pill.color = ''
    return
  }
  // 按钮是 track 直接子级(v-for template 不产出节点), offsetParent 即为 position:relative 的轨道
  pill.x = btn.offsetLeft
  pill.y = btn.offsetTop
  pill.w = btn.offsetWidth
  pill.h = btn.offsetHeight
  const activeTab = props.tabs.find((tab) => tab.key === props.modelValue)
  pill.color = activeTab?.color || ''
  if (!pill.ready) {
    // 首帧先落位再开 transition, 避免从 0,0 滑过来
    requestAnimationFrame(() => {
      pill.ready = true
    })
  }
}

const select = (key) => {
  emit('update:modelValue', key)
  emit('change', key)
  if (props.scroll) {
    nextTick(() => {
      btnRefs.get(key)?.scrollIntoView({
        inline: 'nearest',
        block: 'nearest',
        behavior: reducedMotion.value ? 'auto' : 'smooth',
      })
    })
  }
}

let resizeOb = null
let rafId = 0
const scheduleSync = () => {
  if (rafId) cancelAnimationFrame(rafId)
  rafId = requestAnimationFrame(() => {
    rafId = 0
    syncPill()
  })
}

let settleTimer = 0
onMounted(() => {
  nextTick(() => {
    syncPill()
    if (typeof ResizeObserver !== 'undefined' && trackRef.value) {
      resizeOb = new ResizeObserver(scheduleSync)
      resizeOb.observe(trackRef.value)
      // 观察按钮自身: 文案/i18n/图标异步到位后重测
      for (const el of btnRefs.values()) resizeOb.observe(el)
    }
    window.addEventListener('resize', scheduleSync)
    // 父级入场动画/字体交换后再校一次, 兜底 offset 链偶发 0
    settleTimer = window.setTimeout(scheduleSync, 420)
  })
})

onBeforeUnmount(() => {
  if (rafId) cancelAnimationFrame(rafId)
  if (settleTimer) window.clearTimeout(settleTimer)
  resizeOb?.disconnect()
  window.removeEventListener('resize', scheduleSync)
  btnRefs.clear()
})

watch(
  () => [props.modelValue, props.tabs, props.block, props.scroll, locale.value],
  () => nextTick(scheduleSync),
  { deep: true },
)
</script>

<style scoped>
/* 滑动 pill: macOS segmented 手感, spring-ish 缓动; 位姿用 transform 合成层 */
.seg-tabs-pill {
  top: 0;
  left: 0;
  will-change: transform, width, height;
  transition: none;
}
.seg-tabs-pill.is-ready {
  transition:
    transform 0.34s cubic-bezier(0.32, 0.72, 0, 1),
    width 0.34s cubic-bezier(0.32, 0.72, 0, 1),
    height 0.34s cubic-bezier(0.32, 0.72, 0, 1),
    background-color 0.22s ease,
    box-shadow 0.22s ease,
    opacity 0.18s ease;
}
@media (prefers-reduced-motion: reduce) {
  .seg-tabs-pill.is-ready {
    transition: none;
  }
}
</style>

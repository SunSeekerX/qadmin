<template>
  <el-drawer
    :model-value="modelValue"
    :size="drawerSize"
    direction="rtl"
    append-to-body
    :destroy-on-close="destroyOnClose"
    class="admin-detail-drawer"
    @update:model-value="$emit('update:modelValue', $event)"
    @close="$emit('close')"
  >
    <template #header>
      <div class="flex flex-wrap items-center justify-between gap-2 w-full min-w-0 pr-2">
        <div class="flex flex-col gap-0.5 min-w-0 flex-1">
          <div class="flex flex-wrap items-center gap-2 min-w-0">
            <h3 class="m-0 font-semibold text-[var(--el-text-color-primary)] truncate">{{ title }}</h3>
            <slot name="badge" />
          </div>
          <div v-if="subtitle" class="text-[var(--el-text-color-secondary)] min-w-0">
            <CopyText :value="subtitle" :class="monoSubtitle ? 'font-mono tabular-nums' : ''" nowrap />
          </div>
        </div>
        <div v-if="items.length > 1 && resolvedIndex >= 0" class="flex items-center gap-1.5 shrink-0 [&_.el-button+_.el-button]:!ml-0">
          <span class="text-[var(--el-text-color-secondary)] tabular-nums mr-1">{{ resolvedIndex + 1 }} / {{ items.length }}</span>
          <el-button plain :disabled="!hasPrev || loading" title="上一条（↑）" @click="go(-1)">
            <el-icon aria-hidden="true"><ArrowUp /></el-icon>
            <span class="ml-0.5">上一条</span>
          </el-button>
          <el-button plain :disabled="!hasNext || loading" title="下一条（↓）" @click="go(1)">
            <el-icon aria-hidden="true"><ArrowDown /></el-icon>
            <span class="ml-0.5">下一条</span>
          </el-button>
        </div>
      </div>
    </template>

    <div v-loading="loading" class="admin-drawer-content flex flex-col gap-3 min-h-0 h-full">
      <div v-if="$slots.links" class="admin-drawer-links shrink-0 flex flex-wrap items-center gap-2 pb-2.5 [&_.el-button+_.el-button]:!ml-0">
        <span class="text-[var(--el-text-color-secondary)] mr-0.5">关联排查</span>
        <slot name="links" />
      </div>
      <el-alert v-if="error" :title="error" type="error" :closable="false" show-icon class="shrink-0">
        <template v-if="retryable" #default>
          <el-button link type="danger" :loading="loading" @click="$emit('retry')">重新加载</el-button>
        </template>
      </el-alert>
      <div class="flex-1 min-h-0 overflow-auto flex flex-col gap-3 pr-1">
        <slot />
      </div>
    </div>

    <template #footer>
      <div class="flex flex-wrap items-center justify-between gap-2 w-full [&_.el-button+_.el-button]:!ml-0">
        <div class="flex flex-wrap items-center gap-2">
          <slot name="footer-left" />
        </div>
        <div class="flex flex-wrap items-center gap-2 ml-auto">
          <slot name="footer">
            <el-button @click="$emit('update:modelValue', false)">关闭</el-button>
          </slot>
        </div>
      </div>
    </template>
  </el-drawer>
</template>

<script setup>
import { computed, onBeforeUnmount, onDeactivated, watch } from 'vue'
import { useMediaQuery } from '@vueuse/core'
import { ArrowDown, ArrowUp } from '@element-plus/icons-vue'
import { isNavigationFailure, NavigationFailureType, useRouter } from 'vue-router'

import CopyText from '@/admin/components/CopyText/index.vue'

const props = defineProps({
  modelValue: { type: Boolean, default: false },
  title: { type: String, default: '详情' },
  subtitle: { type: [String, Number], default: '' },
  monoSubtitle: { type: Boolean, default: true },
  size: { type: String, default: '760px' },
  items: { type: Array, default: () => [] },
  currentItem: { type: Object, default: null },
  currentIndex: { type: Number, default: -1 },
  rowKey: { type: [String, Function], default: 'id' },
  loading: { type: Boolean, default: false },
  error: { type: String, default: '' },
  retryable: { type: Boolean, default: false },
  destroyOnClose: { type: Boolean, default: true },
})

const emit = defineEmits(['update:modelValue', 'navigate', 'retry', 'close'])
const router = useRouter()
const narrow = useMediaQuery('(max-width: 767px)')
const drawerSize = computed(() => narrow.value ? '96vw' : `min(${props.size}, 94vw)`)

const keyOf = (item) => {
  if (!item) return undefined
  if (typeof props.rowKey === 'function') return props.rowKey(item)
  return item[props.rowKey]
}

const resolvedIndex = computed(() => {
  if (props.currentIndex >= 0 && props.currentIndex < props.items.length) return props.currentIndex
  if (!props.currentItem || !props.items.length) return -1
  const exact = props.items.indexOf(props.currentItem)
  if (exact >= 0) return exact
  const targetKey = keyOf(props.currentItem)
  if (targetKey === undefined) return -1
  return props.items.findIndex((item) => keyOf(item) === targetKey)
})

const hasPrev = computed(() => resolvedIndex.value > 0)
const hasNext = computed(() => resolvedIndex.value >= 0 && resolvedIndex.value < props.items.length - 1)

const go = (delta) => {
  const nextIndex = resolvedIndex.value + delta
  if (nextIndex < 0 || nextIndex >= props.items.length) return
  emit('navigate', props.items[nextIndex], nextIndex)
}

const onKeydown = (event) => {
  if (!props.modelValue || props.loading || props.items.length <= 1) return
  if (event.metaKey || event.ctrlKey || event.shiftKey) return
  const target = event.target
  if (target && (target.matches?.('input, textarea, select, [contenteditable="true"]') || target.closest?.('.el-select-dropdown, .el-picker-panel'))) return
  if (event.key === 'ArrowUp' && hasPrev.value) {
    event.preventDefault()
    go(-1)
  } else if (event.key === 'ArrowDown' && hasNext.value) {
    event.preventDefault()
    go(1)
  }
}

const close = () => {
  window.removeEventListener('keydown', onKeydown)
  if (props.modelValue) emit('update:modelValue', false)
}
const stopNavigation = router.afterEach((to, from, failure) => {
  if (!failure || isNavigationFailure(failure, NavigationFailureType.duplicated)) close()
})

watch(() => props.modelValue, (open) => {
  if (open) window.addEventListener('keydown', onKeydown)
  else window.removeEventListener('keydown', onKeydown)
}, { immediate: true })

onDeactivated(close)
onBeforeUnmount(() => {
  stopNavigation()
  window.removeEventListener('keydown', onKeydown)
})
</script>

<style>
.admin-detail-drawer .el-drawer__header {
  margin-bottom: 0;
  padding: 14px 18px;
  border-bottom: 1px solid var(--el-border-color-lighter);
}
.admin-detail-drawer .el-drawer__body {
  padding: 14px 18px;
  min-height: 0;
  overflow: hidden;
}
.admin-detail-drawer .el-drawer__footer {
  padding: 12px 18px;
  border-top: 1px solid var(--el-border-color-lighter);
}
.admin-drawer-links {
  border: 0;
  border-bottom: 1px solid var(--el-border-color-lighter);
}
</style>

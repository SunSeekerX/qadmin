<!-- 紧凑已选筛选条件 Chips 条: 无生效筛选时完全不渲染(占 0 高度), 点击单个 x 立即移除并重查 -->
<template>
  <div
    v-if="items.length"
    class="admin-active-filter-chips flex flex-wrap items-center gap-1.5"
    :class="compact ? 'pt-1' : 'pt-1.5'"
    role="region"
    aria-label="已应用的筛选条件"
  >
    <span class="inline-flex items-center gap-1 text-xs text-t-muted shrink-0 select-none">
      <el-icon><Filter /></el-icon>
      <span>已筛选 {{ items.length }} 项</span>
    </span>
    <span
      v-for="item in items"
      :key="item.key"
      class="admin-filter-chip inline-flex items-center gap-1 rounded px-2 py-0.5 text-xs max-w-full"
      :class="item.pending ? 'admin-filter-chip--pending' : 'admin-filter-chip--active'"
    >
      <span class="text-t-secondary shrink-0">{{ item.label }}:</span>
      <span class="font-medium truncate max-w-56" :title="item.valueText">{{ item.valueText }}</span>
      <span v-if="item.pending" class="admin-filter-chip__pending shrink-0">(待应用)</span>
      <button
        v-if="item.removable !== false"
        type="button"
        class="admin-filter-chip__close inline-flex items-center justify-center rounded-full border-0 bg-transparent p-0 cursor-pointer shrink-0"
        :aria-label="`移除 ${item.label} 筛选`"
        @click="onRemove(item)"
      >
        <el-icon><Close /></el-icon>
      </button>
    </span>
    <button
      v-if="showClear && items.length > 1"
      type="button"
      class="admin-filter-chip__clear inline-flex items-center gap-1 rounded px-2 py-0.5 text-xs cursor-pointer shrink-0"
      @click="emit('clear')"
    >
      {{ clearLabel }}
    </button>
  </div>
</template>

<script setup>
import { Close, Filter } from '@element-plus/icons-vue'

defineProps({
  items: { type: Array, default: () => [] },
  clearLabel: { type: String, default: '全部清除' },
  showClear: { type: Boolean, default: true },
  compact: { type: Boolean, default: false },
})

const emit = defineEmits(['remove', 'clear'])

const onRemove = (item) => {
  if (typeof item.remove === 'function') item.remove()
  emit('remove', item)
}
</script>

<style scoped>
.admin-filter-chip {
  line-height: 1.45;
  border: 1px solid var(--filter-active-border, var(--el-color-primary-light-5));
  background: var(--filter-active-bg, var(--el-color-primary-light-9));
  color: var(--filter-active-text, var(--el-color-primary));
}

.admin-filter-chip--pending {
  border-style: dashed;
  border-color: var(--filter-pending-border, var(--el-color-warning));
  background: var(--filter-pending-bg, var(--el-color-warning-light-9));
  color: var(--el-text-color-primary);
}

.admin-filter-chip__pending {
  color: var(--el-color-warning);
  font-size: 0.9em;
}

.admin-filter-chip__close {
  width: 16px;
  height: 16px;
  color: inherit;
  opacity: 0.72;
  transition:
    opacity 0.15s ease,
    background-color 0.15s ease;
}

.admin-filter-chip__close:hover {
  opacity: 1;
  background: color-mix(in srgb, currentColor 14%, transparent);
}

.admin-filter-chip__clear {
  line-height: 1.45;
  border: 1px solid var(--el-border-color);
  background: var(--el-fill-color-light);
  color: var(--el-text-color-regular);
  transition:
    color 0.15s ease,
    border-color 0.15s ease,
    background-color 0.15s ease;
}

.admin-filter-chip__clear:hover {
  color: var(--el-color-primary);
  border-color: var(--filter-active-border, var(--el-color-primary-light-5));
  background: var(--filter-active-bg, var(--el-color-primary-light-9));
}
</style>

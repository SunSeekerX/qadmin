<template>
  <section class="admin-filter-bar shrink-0 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-2.5 py-1.5 flex flex-col gap-1.5">
    <div v-if="quickOptions.length || $slots.quick || $slots.headerRight" class="flex flex-wrap items-center justify-between gap-1.5" :class="{ 'admin-filter-divider-b pb-1': showForm || $slots.toolbar || hint }">
      <div class="flex flex-wrap items-center gap-1.5 min-w-0">
        <span v-if="quickLabel" class="text-[var(--el-text-color-secondary)] mr-0.5 whitespace-nowrap">{{ quickLabel }}</span>
        <slot name="quick">
          <button
            v-for="item in quickOptions"
            :key="String(item.value)"
            type="button"
            class="admin-quick-pill inline-flex items-center gap-1.5 rounded-md px-2.5 py-1 border border-solid transition-colors cursor-pointer"
            :class="isQuickActive(item.value) ? 'admin-quick-pill--active' : 'admin-quick-pill--idle'"
            @click="selectQuick(item.value)"
          >
            <span v-if="item.dot" class="admin-quick-dot rounded-full shrink-0" :class="`admin-quick-dot--${item.dot}`" aria-hidden="true" />
            <span>{{ item.label }}</span>
            <span v-if="item.count != null" class="tabular-nums opacity-80">{{ item.count }}</span>
          </button>
        </slot>
      </div>
      <div v-if="$slots.headerRight" class="flex flex-wrap items-center gap-2 shrink-0 [&_.el-button+_.el-button]:!ml-0">
        <slot name="headerRight" />
      </div>
    </div>
    <el-form
      v-if="showForm"
      v-filter-scope="scopeOptions"
      class="admin-filter-form flex flex-wrap items-center gap-1.5 [&_.el-form-item]:!m-0 [&_.el-button+_.el-button]:!ml-0"
      :disabled="disabled"
      @submit.prevent="$emit('submit')"
    >
      <slot />
      <div v-if="$slots.actions" class="admin-filter-actions flex flex-wrap items-center gap-1.5 ml-auto">
        <slot name="actions" />
      </div>
    </el-form>
    <div v-if="activeFilters.length" class="admin-filter-divider-t">
      <AdminActiveFilterChips
        :items="activeFilters"
        compact
        @remove="$emit('remove-filter', $event)"
        @clear="$emit('clear-filters')"
      />
    </div>
    <div v-if="$slots.toolbar || hint" class="admin-filter-divider-t flex flex-wrap items-center justify-between gap-2 pt-1.5 [&_.el-button+_.el-button]:!ml-0">
      <div v-if="$slots.toolbar" class="flex flex-wrap items-center gap-1.5">
        <slot name="toolbar" />
      </div>
      <span v-if="hint" class="text-[var(--el-text-color-secondary)] leading-relaxed">{{ hint }}</span>
    </div>
  </section>
</template>

<script setup>
import { computed } from 'vue'

import AdminActiveFilterChips from '@/admin/components/admin_active_filter_chips.vue'

const props = defineProps({
  quickOptions: { type: Array, default: () => [] },
  quickValue: { type: [String, Number, Boolean], default: '' },
  quickLabel: { type: String, default: '' },
  hint: { type: String, default: '' },
  disabled: { type: Boolean, default: false },
  showForm: { type: Boolean, default: true },
  activeFilters: { type: Array, default: () => [] },
  activeCount: { type: Number, default: undefined },
  pendingCount: { type: Number, default: undefined },
  manualSearch: { type: [Boolean, String], default: 'auto' },
  autoPrefix: { type: Boolean, default: true },
  appliedKey: { default: undefined },
})

const emit = defineEmits(['submit', 'update:quickValue', 'quick-change', 'remove-filter', 'clear-filters'])

const scopeOptions = computed(() => ({
  manual: props.manualSearch,
  autoPrefix: props.autoPrefix,
  activeCount: props.activeCount,
  pendingCount: props.pendingCount,
  appliedKey: props.appliedKey,
}))

const isQuickActive = (value) => String(props.quickValue ?? '') === String(value ?? '')
const selectQuick = (value) => {
  if (props.disabled) return
  emit('update:quickValue', value)
  emit('quick-change', value)
}
</script>

<style scoped>
.admin-filter-bar {
  font-size: var(--admin-font-reference, 14px);
}
.admin-filter-divider-b {
  border: 0;
  border-bottom: 1px solid var(--el-border-color-extra-light);
}
.admin-filter-divider-t {
  border: 0;
  border-top: 1px solid var(--el-border-color-extra-light);
}
.admin-filter-form :deep(.el-date-editor),
.admin-filter-form :deep(.el-date-editor.el-input__wrapper) {
  flex: 0 0 auto;
  max-width: 100%;
}
.admin-filter-form :deep(.el-date-editor--daterange.el-input__wrapper) {
  width: calc(var(--admin-font-reference, 14px) * 14.5 + 66px) !important;
}
.admin-filter-form :deep(.el-date-editor--datetimerange.el-input__wrapper) {
  width: calc(var(--admin-font-reference, 14px) * 23.5 + 76px) !important;
}
.admin-filter-form :deep(.el-range-editor .el-range-separator) {
  flex: 0 0 auto;
  padding: 0 6px;
}
.admin-filter-form :deep(.el-range-editor .el-range-input) {
  width: auto;
  flex: 1 1 0;
  min-width: 0;
  font-variant-numeric: tabular-nums;
}
.admin-filter-form :deep(.el-form-item__label) {
  padding-right: 6px;
  color: var(--el-text-color-secondary);
}
.admin-quick-pill {
  font: inherit;
  font-size: var(--admin-font-reference, 14px);
  line-height: 1.35;
}
.admin-quick-pill--idle {
  color: var(--el-text-color-regular);
  background: transparent;
  border-color: transparent;
}
.admin-quick-pill--idle:hover {
  color: var(--el-text-color-primary);
  background: var(--el-fill-color-light);
  border-color: var(--el-border-color-lighter);
}
.admin-quick-pill--active {
  color: var(--el-color-primary);
  font-weight: 600;
  background: color-mix(in srgb, var(--el-color-primary) 12%, transparent);
  border-color: color-mix(in srgb, var(--el-color-primary) 35%, transparent);
}
.admin-quick-dot {
  width: 7px;
  height: 7px;
}
.admin-quick-dot--success { background: var(--el-color-success); }
.admin-quick-dot--warning { background: var(--el-color-warning); }
.admin-quick-dot--danger { background: var(--el-color-danger); }
.admin-quick-dot--primary { background: var(--el-color-primary); }
.admin-quick-dot--info { background: var(--el-color-info); }
</style>

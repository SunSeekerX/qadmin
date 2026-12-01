<template>
  <section class="admin-kv-section shrink-0 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] overflow-hidden">
    <header v-if="title || $slots.extra" class="admin-kv-header flex flex-wrap items-center justify-between gap-2 px-3.5 py-2 bg-[var(--el-fill-color-lighter)]">
      <div class="flex items-center gap-2 min-w-0">
        <h4 class="m-0 font-semibold text-[var(--el-text-color-primary)]">{{ title }}</h4>
        <span v-if="subtitle" class="text-[var(--el-text-color-secondary)]">{{ subtitle }}</span>
      </div>
      <div v-if="$slots.extra" class="flex flex-wrap items-center gap-1.5 [&_.el-button+_.el-button]:!ml-0">
        <slot name="extra" />
      </div>
    </header>
    <dl v-if="visibleItems.length" class="admin-kv-grid m-0 grid" :class="columns === 1 ? 'grid-cols-1' : 'grid-cols-1 sm:grid-cols-2'">
      <div
        v-for="(item, index) in visibleItems"
        :key="item.key || item.label || index"
        class="admin-kv-item flex flex-col gap-0.5 px-3.5 py-2.5 min-w-0"
        :class="item.span === 2 && columns !== 1 ? 'sm:col-span-2' : ''"
      >
        <dt class="text-[var(--el-text-color-secondary)] leading-snug">{{ item.label }}</dt>
        <dd class="m-0 min-w-0 text-[var(--el-text-color-primary)] leading-relaxed flex flex-wrap items-center gap-2">
          <AdminStatusDot v-if="item.dot" :type="item.tagType || 'info'" :label="String(item.displayValue ?? item.value ?? item.placeholder ?? '—')" :pulse="item.pulse" />
          <el-tag v-else-if="item.tag" :type="item.tagType || 'info'" effect="light">
            <CopyText v-if="item.copy !== false" :value="item.displayValue ?? item.value" :copy-value="item.displayValue !== undefined ? item.value : undefined" :placeholder="item.placeholder || '—'" :class="item.mono ? 'font-mono tabular-nums' : ''" />
            <template v-else>{{ item.displayValue ?? item.value ?? item.placeholder ?? '—' }}</template>
          </el-tag>
          <CopyText
            v-else-if="item.copy !== false"
            :value="item.displayValue ?? item.value"
            :copy-value="item.displayValue !== undefined ? item.value : undefined"
            :placeholder="item.placeholder || '—'"
            :nowrap="item.nowrap"
            :class="[item.mono ? 'font-mono tabular-nums' : '', item.valueClass]"
          />
          <span v-else :class="[item.mono ? 'font-mono tabular-nums' : '', item.valueClass]">{{ item.displayValue ?? item.value ?? item.placeholder ?? '—' }}</span>
          <el-button
            v-if="item.link && item.link.path"
            link
            type="primary"
            @click="navigate(item.link)"
          >{{ item.link.label || '查看' }}</el-button>
        </dd>
      </div>
    </dl>
    <div v-if="$slots.default" class="p-3.5">
      <slot />
    </div>
  </section>
</template>

<script setup>
import { computed } from 'vue'
import { useRouter } from 'vue-router'

import CopyText from '@/admin/components/CopyText/index.vue'
import AdminStatusDot from './admin_status_dot.vue'

const props = defineProps({
  title: { type: String, default: '' },
  subtitle: { type: String, default: '' },
  items: { type: Array, default: () => [] },
  columns: { type: Number, default: 2 },
})

const router = useRouter()
const visibleItems = computed(() => (props.items || []).filter((item) => item && !item.hidden))
const navigate = (link) => {
  if (!link?.path) return
  void router.push({ path: link.path, query: link.query || {} })
}
</script>

<style scoped>
.admin-kv-section {
  font-size: var(--admin-font-reference, 14px);
}
.admin-kv-header {
  border: 0;
  border-bottom: 1px solid var(--el-border-color-extra-light);
}
.admin-kv-item {
  border: 0;
  border-bottom: 1px solid var(--el-border-color-extra-light);
}
.admin-kv-item:last-child {
  border-bottom: 0;
}
</style>

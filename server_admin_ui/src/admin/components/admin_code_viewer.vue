<template>
  <section class="admin-code-viewer shrink-0 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] overflow-hidden flex flex-col">
    <header class="admin-code-header flex flex-wrap items-center justify-between gap-2 px-3.5 py-2 bg-[var(--el-fill-color-lighter)]">
      <div class="flex flex-wrap items-center gap-2 min-w-0">
        <h4 v-if="title" class="m-0 font-semibold text-[var(--el-text-color-primary)]">{{ title }}</h4>
        <span v-if="summaryBadge" class="text-[var(--el-text-color-secondary)] tabular-nums">{{ summaryBadge }}</span>
      </div>
      <div class="flex flex-wrap items-center gap-1.5 [&_.el-button+_.el-button]:!ml-0">
        <el-input
          v-if="showSearch"
          v-model="keyword"
          clearable
          placeholder="筛选行内容…"
          aria-label="筛选代码行"
          class="!w-44"
        />
        <el-button v-if="isJson && hasContent" plain @click="treeMode = !treeMode">
          {{ treeMode ? '原始 JSON' : '结构折叠' }}
        </el-button>
        <el-button v-if="isJson && treeMode && hasContent" plain @click="toggleAll">
          {{ allExpanded ? '全部折叠' : '全部展开' }}
        </el-button>
        <el-button v-if="hasContent" plain @click="copyAll">复制</el-button>
        <slot name="actions" />
      </div>
    </header>

    <div v-if="!hasContent" class="px-3.5 py-4 text-[var(--el-text-color-secondary)]">{{ placeholder }}</div>
    <div v-else-if="isJson && treeMode && !keyword.trim()" class="admin-code-tree overflow-auto p-3 font-mono" :style="{ maxHeight }">
      <div v-for="entry in topEntries" :key="entry.id" class="admin-json-entry">
        <details v-if="entry.isComplex" :open="allExpanded" class="admin-json-details">
          <summary class="cursor-pointer select-none py-0.5 text-[var(--el-text-color-primary)]">
            <span class="admin-json-key">{{ entry.key }}</span>
            <span class="text-[var(--el-text-color-secondary)] ml-1.5">{{ entry.meta }}</span>
          </summary>
          <pre class="admin-code-pre m-0 ml-4 mt-1 pl-2.5 border-0 border-l-2 border-solid border-[var(--el-border-color)]">{{ entry.formatted }}</pre>
        </details>
        <div v-else class="py-0.5 flex flex-wrap items-baseline gap-1.5">
          <span class="admin-json-key shrink-0">{{ entry.key }}:</span>
          <span :class="entry.valueClass" class="break-words">{{ entry.display }}</span>
        </div>
      </div>
    </div>
    <pre v-else class="admin-code-pre m-0 overflow-auto p-3.5 font-mono" :style="{ maxHeight }">{{ filteredText }}</pre>
  </section>
</template>

<script setup>
import { computed, ref } from 'vue'

import { copyToClipboard } from '@/admin/libs/modal.js'
import { inspectJsonPreview } from '@/admin/libs/json_preview.js'

const props = defineProps({
  title: { type: String, default: '' },
  value: { type: [String, Number, Boolean, Object, Array], default: '' },
  placeholder: { type: String, default: '暂无数据' },
  maxHeight: { type: String, default: '360px' },
  searchable: { type: Boolean, default: true },
  defaultTree: { type: Boolean, default: false },
})

const keyword = ref('')
const treeMode = ref(props.defaultTree)
const allExpanded = ref(true)

const rawText = computed(() => {
  if (props.value == null || props.value === '') return ''
  return typeof props.value === 'object' ? JSON.stringify(props.value, null, 2) : String(props.value)
})
const parsedJson = computed(() => inspectJsonPreview(rawText.value))
const isJson = computed(() => parsedJson.value !== null)
const hasContent = computed(() => rawText.value.length > 0)
const lines = computed(() => hasContent.value ? rawText.value.split('\n') : [])
const showSearch = computed(() => props.searchable && (lines.value.length > 5 || keyword.value.length > 0))

const filteredText = computed(() => {
  const needle = keyword.value.trim().toLowerCase()
  if (!needle) return rawText.value
  const matched = lines.value.filter((line) => line.toLowerCase().includes(needle))
  return matched.length ? matched.join('\n') : `未匹配到包含“${keyword.value.trim()}”的内容`
})

const summaryBadge = computed(() => {
  if (!hasContent.value) return ''
  if (isJson.value) {
    const { isArray, entries } = parsedJson.value
    const count = `${entries.length} ${isArray ? '项' : '字段'}`
    return `JSON · ${count} · ${lines.value.length} 行`
  }
  return `${lines.value.length} 行`
})

const topEntries = computed(() => (parsedJson.value?.entries || []).map(entry => ({
  ...entry,
  valueClass: entry.valueType === 'null' ? 'text-[var(--el-text-color-secondary)]'
    : entry.valueType === 'boolean' ? 'text-[var(--el-color-warning)]'
      : entry.valueType === 'number' ? 'text-[var(--el-color-primary)] tabular-nums'
        : 'text-[var(--el-color-success)]',
})))

const toggleAll = () => { allExpanded.value = !allExpanded.value }
const copyAll = () => { if (hasContent.value) void copyToClipboard(rawText.value) }
</script>

<style scoped>
.admin-code-viewer {
  font-size: var(--admin-font-reference, 14px);
}
.admin-code-header {
  border: 0;
  border-bottom: 1px solid var(--el-border-color-extra-light);
}
.admin-code-pre {
  font-family: var(--t-font-mono, ui-monospace, SFMono-Regular, Menlo, Consolas, monospace);
  font-size: var(--admin-font-reference, 14px);
  line-height: 1.65;
  white-space: pre-wrap;
  word-break: normal;
  overflow-wrap: anywhere;
  color: var(--el-text-color-regular);
}
.admin-json-key {
  color: var(--el-color-primary);
  font-weight: 600;
}
</style>

<script setup>
// 表格自定义展开按钮 + ID 标签（官方 expand 图标列用 tbl-expand-hidden 隐藏）
import { ArrowRight } from '@element-plus/icons-vue'

import { copyToClipboard } from '@/admin/libs/modal.js'

const props = defineProps({
  id: { type: [String, Number], required: true },
  expanded: { type: Boolean, default: false },
  // 前缀文案，默认 "ID" → 显示 "ID 123"；传空串则只显示编号
  prefix: { type: String, default: 'ID' },
  copyable: { type: Boolean, default: true },
  iconSize: { type: Number, default: 14 },
})

const emit = defineEmits(['toggle'])

const labelText = () => {
  const idText = String(props.id ?? '')
  return props.prefix ? `${props.prefix} ${idText}` : idText
}

const onToggle = () => emit('toggle')

const onCopy = () => {
  if (!props.copyable) return
  copyToClipboard(String(props.id ?? ''))
}
</script>

<template>
  <div class="tbl-expand-id-cell">
    <button
      type="button"
      class="tbl-expand-btn"
      :class="{ 'is-expanded': expanded }"
      :aria-label="expanded ? '收起当前行' : '展开当前行'"
      :aria-expanded="expanded"
      @click.stop="onToggle"
    >
      <el-icon :size="iconSize"><ArrowRight /></el-icon>
    </button>
    <span
      class="tbl-expand-id-label"
      :class="{ 'is-static': !copyable }"
      @click.stop="onCopy"
    >{{ labelText() }}</span>
  </div>
</template>

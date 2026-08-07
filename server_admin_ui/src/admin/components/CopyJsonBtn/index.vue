<!-- 配置复制按钮(共享)：一键复制当前 JSON/文本配置到剪贴板，方便跨渠道/分组/环境粘贴复用 -->
<template>
  <el-button :disabled="disabled || isEmpty" @click="copyToClipboard(text, { silent: true })">
    <el-icon class="mr-1"><CopyDocument /></el-icon>复制
  </el-button>
</template>

<script setup>
import { computed } from 'vue'

import { copyToClipboard } from '@/admin/libs/modal.js'

// value 传字符串=原样复制(用户正在编辑的文本)，传对象/数组=格式化成 2 空格缩进 JSON
const props = defineProps({
  value: { type: [String, Object, Array], default: '' },
  disabled: { type: Boolean, default: false },
})

// 空数组/空对象是合法配置(空模型限制、空映射)，照样可复制；只有没值才禁用
const text = computed(() => props.value == null ? '' : (typeof props.value === 'string' ? props.value : JSON.stringify(props.value, null, 2)).trim())
const isEmpty = computed(() => !text.value)
</script>

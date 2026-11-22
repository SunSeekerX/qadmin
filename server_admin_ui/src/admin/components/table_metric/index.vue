<template>
  <CopyText :value="display" :copy-value="value" :title="exact" class="monitor-number" nowrap />
</template>

<script setup>
import { computed } from 'vue'

import * as numbers from '@/shared/libs/number_format.js'
import CopyText from '@/admin/components/CopyText/index.vue'

const props = defineProps({ value: { type: [String, Number], default: null }, kind: { type: String, default: 'count' } })
const formatters = { count: numbers.formatCount, bytes: numbers.formatBytes, duration: numbers.formatDuration }
const display = computed(() => props.value == null ? '' : formatters[props.kind](props.value))
const exact = computed(() => props.value == null ? '' : numbers.formatThousands(props.value) + ({ count: '', bytes: ' B', duration: ' ms' })[props.kind] + ', 点击复制原值')
</script>

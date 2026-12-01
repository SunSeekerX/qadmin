<template>
  <span ref="probe" aria-hidden="true" class="absolute invisible pointer-events-none w-max whitespace-nowrap text-[var(--el-table-font-size,var(--el-font-size-base))]"><CopyText value="2000-12-30 23:59:59" nowrap /></span>
</template>
<script setup>
import { ref } from 'vue'
import { useResizeObserver } from '@vueuse/core'

import CopyText from '@/admin/components/CopyText/index.vue'

const width = defineModel({ type: Number })
const probe = ref(null)
// The actual copy control follows font, density and interaction preferences.
useResizeObserver(probe, () => { if (probe.value) width.value = Math.ceil(probe.value.getBoundingClientRect().width) + 48 })
</script>

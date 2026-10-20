<template>
  <div class="inline-flex items-center">
    <el-select
      v-model="baseFontSize"
      class="font-size-select field-w-[88px]"
      filterable
      :aria-label="`基准字号 ${baseFontSize}px`"
    >
      <el-option
        v-for="fontSize in ADMIN_BASE_FONT_SIZES"
        :key="fontSize"
        :label="`${fontSize}px${fontSize === DEFAULT_ADMIN_BASE_FONT_SIZE ? '（默认）' : ''}`"
        :value="fontSize"
      />
    </el-select>
  </div>
</template>

<script setup>
import useAppStore from '@/admin/store/modules/app.js'
import { ADMIN_BASE_FONT_SIZES, DEFAULT_ADMIN_BASE_FONT_SIZE } from '@/admin/libs/font_settings.js'

const appStore = useAppStore()
const baseFontSize = computed({
  get: () => appStore.baseFontSize,
  set: (value) => appStore.setBaseFontSize(value),
})
</script>

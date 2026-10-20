<template>
  <div class="inline-flex items-center">
    <el-select
      v-model="fontFamily"
      class="font-family-select field-w-[160px]"
      filterable
      :aria-label="`字体 ${currentLabel}`"
    >
      <el-option v-for="option in ADMIN_FONT_FAMILY_OPTIONS" :key="option.value" :label="option.label" :value="option.value" />
    </el-select>
  </div>
</template>

<script setup>
import useSettingsStore from '@/admin/store/modules/settings.js'
import { ADMIN_FONT_FAMILY_OPTIONS } from '@/admin/libs/font_settings.js'

const settingsStore = useSettingsStore()
const fontFamily = computed({
  get: () => settingsStore.fontFamily,
  set: (value) => settingsStore.changeSetting({ key: 'fontFamily', value }),
})
const currentLabel = computed(() => ADMIN_FONT_FAMILY_OPTIONS.find((option) => option.value === fontFamily.value)?.label ?? '字体')
</script>

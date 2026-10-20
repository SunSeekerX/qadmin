<template>
  <section class="display-settings space-y-2 mb-3">
    <div class="grid grid-cols-[88px_minmax(0,1fr)] items-center gap-2">
      <span>基准字号</span>
      <el-select :model-value="appStore.baseFontSize" filterable aria-label="基准字号" @update:model-value="appStore.setBaseFontSize">
        <el-option v-for="size in fontSizes" :key="size" :value="size" :label="size + 'px'" />
      </el-select>
    </div>
    <div class="grid grid-cols-[88px_minmax(0,1fr)] items-center gap-2">
      <span>显示密度</span>
      <el-segmented :model-value="appStore.size" :options="sizeOptions" block aria-label="显示密度" @update:model-value="appStore.setSize" />
    </div>
    <div class="grid grid-cols-[88px_minmax(0,1fr)] items-center gap-2">
      <span>明暗模式</span>
      <el-segmented v-model="colorMode" :options="colorOptions" block aria-label="明暗模式" />
    </div>
    <section v-for="group in groups" :key="group.key" class="border-t border-[var(--t-border)] pt-2">
      <h3 class="text-sm font-semibold my-1">{{ group.label }}</h3>
      <div v-for="field in fieldsForGroup(group.key)" :key="field.key" class="grid grid-cols-[88px_minmax(0,1fr)] items-center gap-2 mb-2">
        <span>{{ field.label }}</span>
        <el-segmented v-if="fieldOptions(field).length <= 3" :model-value="fieldValue(field)" :options="fieldOptions(field)" block :aria-label="field.label" @update:model-value="changeField(field, $event)" />
        <el-select v-else :model-value="fieldValue(field)" filterable :aria-label="field.label" @update:model-value="changeField(field, $event)">
          <el-option v-for="option in fieldOptions(field)" :key="option.value" :label="option.label" :value="option.value" />
        </el-select>
      </div>
    </section>
    <div class="flex flex-wrap items-center gap-2">
      <el-button plain icon="Refresh" @click="resetDisplay">恢复显示默认</el-button>
      <span class="text-xs text-[var(--t-text-secondary)]">自动保存在当前浏览器</span>
    </div>
  </section>
</template>

<script setup>
import useAppStore from '@/admin/store/modules/app.js'
import useSettingsStore from '@/admin/store/modules/settings.js'
import * as nativeFonts from '@/admin/libs/font_settings.js'
import { colorMode } from '@/admin/libs/dark_mode.js'
import { useAdminDisplay } from '@/admin/libs/display.js'
import * as catalog from '@/shared/libs/display_preferences.js'

const appStore = useAppStore()
const settingsStore = useSettingsStore()
const { preferences, setPreference, resetPreferences } = useAdminDisplay()
const groups = catalog.DISPLAY_GROUPS
const colorOptions = catalog.COLOR_MODE_OPTIONS
const sizeOptions = [{ value: 'small', label: '紧凑' }, { value: 'default', label: '标准' }, { value: 'large', label: '宽松' }]
const fontSizes = nativeFonts.ADMIN_BASE_FONT_SIZES
const fieldsForGroup = (group) => catalog.DISPLAY_FIELDS.filter((field) => field.group === group)
const fieldOptions = (field) => field.key === 'fontFamily' ? nativeFonts.ADMIN_FONT_FAMILY_OPTIONS : field.options
const fieldValue = (field) => field.key === 'fontFamily' ? settingsStore.fontFamily : preferences[field.key]
const changeField = (field, value) => {
  if (field.key === 'fontFamily') settingsStore.changeSetting({ key: 'fontFamily', value })
  else setPreference(field.key, value)
}
const resetDisplay = () => {
  resetPreferences()
  appStore.setBaseFontSize(nativeFonts.DEFAULT_ADMIN_BASE_FONT_SIZE)
  appStore.setSize('small')
  settingsStore.changeSetting({ key: 'fontFamily', value: nativeFonts.DEFAULT_ADMIN_FONT_FAMILY })
  colorMode.value = 'auto'
}
</script>

<style scoped>
.display-settings :deep(.el-segmented__item) { min-width: 0; padding-inline: 5px; }
.display-settings :deep(.el-segmented__item-label) { white-space: normal; overflow-wrap: anywhere; line-height: 1.25; }
</style>

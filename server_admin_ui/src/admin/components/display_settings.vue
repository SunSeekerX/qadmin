<template>
  <section class="mb-4">
    <div v-for="group in groups" :key="group.key" class="mb-3">
      <h3 class="flex items-center gap-1.5 px-1 pb-1.5 text-sm font-semibold text-[var(--t-text-secondary)]">
        <Icon :icon="group.icon" class="w-4 h-4" />
        {{ group.label }}
      </h3>
      <div class="display-group-card">
        <div v-for="row in group.rows" :key="row.key" class="display-setting-row">
          <div class="display-setting-label">
            <span>{{ row.label }}</span>
            <span v-if="row.changed" class="display-changed-dot" title="已修改" />
          </div>
          <el-segmented
            v-if="!row.select"
            :model-value="row.value"
            :options="row.options"
            block
            class="display-settings-segments"
            :aria-label="row.label"
            @update:model-value="row.set"
          />
          <el-select v-else :model-value="row.value" filterable :aria-label="row.label" @update:model-value="row.set">
            <el-option v-for="option in row.options" :key="option.value" :label="option.label" :value="option.value">
              <span :style="option.style">{{ option.label }}</span>
            </el-option>
          </el-select>
        </div>
      </div>
    </div>
    <div class="flex flex-wrap items-center justify-between gap-2">
      <el-button plain :disabled="!changedCount" @click="resetDisplay">
        <Icon icon="lucide:rotate-ccw" class="w-4 h-4 mr-1" />
        恢复显示默认
        <span v-if="changedCount" class="display-reset-count">{{ changedCount }}</span>
      </el-button>
      <el-button type="primary" plain title="复制当前全部显示设置 (JSON), 可用于反馈或设为默认" @click="copySettings">
        <Icon icon="lucide:copy" class="w-4 h-4 mr-1" />
        复制设置
      </el-button>
    </div>
    <div v-if="copyFallback" class="mt-2 flex flex-col gap-1.5 text-sm text-[var(--el-color-warning)]" role="alert">
      <span>浏览器拒绝了剪贴板访问。下方文本已选中, 按 Ctrl+C 复制。</span>
      <el-input ref="fallbackRef" :model-value="copyFallback" type="textarea" :rows="5" readonly class="font-mono" />
    </div>
    <p class="mt-2 text-sm text-[var(--t-text-secondary)]">自动保存在当前浏览器</p>
  </section>
</template>

<script setup>
import { Icon } from '@iconify/vue'

import useAppStore from '@/admin/store/modules/app.js'
import useSettingsStore from '@/admin/store/modules/settings.js'
import * as nativeFonts from '@/admin/libs/font_settings.js'
import { colorMode } from '@/admin/libs/dark_mode.js'
import { useAdminDisplay } from '@/admin/libs/display.js'
import { ADMIN_DISPLAY_DEFAULTS, ADMIN_LAYOUT_DEFAULTS } from '@/admin/libs/display_defaults.js'
import { copyToClipboard } from '@/admin/libs/modal.js'
import * as catalog from '@/shared/libs/display_preferences.js'

const appStore = useAppStore()
const settingsStore = useSettingsStore()
const { preferences, setPreference, resetPreferences } = useAdminDisplay()
const DEFAULT_SIZE = ADMIN_LAYOUT_DEFAULTS.size
const DEFAULT_COLOR_MODE = ADMIN_LAYOUT_DEFAULTS.colorMode
const groupIcons = {
  layout: 'lucide:layout-panel-left',
  appearance: 'lucide:palette',
  text: 'lucide:type',
  interaction: 'lucide:mouse-pointer-click',
  reading: 'lucide:book-open',
}
const sizeOptions = [
  { value: 'small', label: '紧凑' },
  { value: 'default', label: '标准' },
  { value: 'large', label: '宽松' },
]
const fontStacks = {
  fontFamily: Object.fromEntries(nativeFonts.ADMIN_FONT_FAMILY_OPTIONS.map((option) => [option.value, option.stack])),
  codeFont: catalog.DISPLAY_CODE_FONTS,
}
const makeRow = ({ key, label, value, defaultValue, options, set }) => ({
  key,
  label,
  value,
  set,
  changed: value !== defaultValue,
  // 选项不超过 3 个平铺点选, 其余用可搜索下拉; 字体项在选项里预览字形
  select: options.length > 3,
  options: options.map((option) => ({
    value: option.value,
    label: option.label,
    style: fontStacks[key]?.[option.value] ? { fontFamily: fontStacks[key][option.value] } : undefined,
  })),
})
const fieldRow = (field) =>
  field.key === 'fontFamily'
    ? makeRow({
        key: field.key,
        label: field.label,
        value: settingsStore.fontFamily,
        defaultValue: nativeFonts.DEFAULT_ADMIN_FONT_FAMILY,
        options: nativeFonts.ADMIN_FONT_FAMILY_OPTIONS,
        set: (value) => settingsStore.changeSetting({ key: 'fontFamily', value }),
      })
    : makeRow({
        key: field.key,
        label: field.label,
        value: preferences[field.key],
        defaultValue: ADMIN_DISPLAY_DEFAULTS[field.key],
        options: field.options,
        set: (value) => setPreference(field.key, value),
      })
const groups = computed(() => [
  {
    key: 'layout',
    label: '布局',
    icon: groupIcons.layout,
    rows: [
      makeRow({
        key: 'baseFontSize',
        label: '基准字号',
        value: appStore.baseFontSize,
        defaultValue: nativeFonts.DEFAULT_ADMIN_BASE_FONT_SIZE,
        options: nativeFonts.ADMIN_BASE_FONT_SIZES.map((size) => ({ value: size, label: size + 'px' })),
        set: appStore.setBaseFontSize,
      }),
      makeRow({
        key: 'size',
        label: '显示密度',
        value: appStore.size,
        defaultValue: DEFAULT_SIZE,
        options: sizeOptions,
        set: appStore.setSize,
      }),
    ],
  },
  ...catalog.DISPLAY_GROUPS.map((group) => ({
    key: group.key,
    label: group.label,
    icon: groupIcons[group.key],
    rows: [
      ...(group.key === 'appearance'
        ? [
            makeRow({
              key: 'colorMode',
              label: '明暗模式',
              value: colorMode.value,
              defaultValue: DEFAULT_COLOR_MODE,
              options: catalog.COLOR_MODE_OPTIONS,
              set: (value) => {
                colorMode.value = value
              },
            }),
          ]
        : []),
      ...catalog.DISPLAY_FIELDS.filter((field) => field.group === group.key).map(fieldRow),
    ],
  })),
])
const changedCount = computed(() =>
  groups.value.reduce((count, group) => count + group.rows.filter((row) => row.changed).length, 0),
)
const resetDisplay = () => {
  resetPreferences()
  appStore.setBaseFontSize(nativeFonts.DEFAULT_ADMIN_BASE_FONT_SIZE)
  appStore.setSize(DEFAULT_SIZE)
  settingsStore.changeSetting({ key: 'fontFamily', value: nativeFonts.DEFAULT_ADMIN_FONT_FAMILY })
  colorMode.value = DEFAULT_COLOR_MODE
}
const copyFallback = ref('')
const fallbackRef = ref(null)
// 复制完整设置快照; 剪贴板被拒时给出已选中文本供手动复制
const copySettings = async () => {
  const text = JSON.stringify(
    {
      baseFontSize: appStore.baseFontSize,
      size: appStore.size,
      colorMode: colorMode.value,
      ...preferences,
      fontFamily: settingsStore.fontFamily,
    },
    null,
    2,
  )
  copyFallback.value = ''
  if (await copyToClipboard(text, { silent: true })) return
  copyFallback.value = text
  await nextTick()
  fallbackRef.value?.focus()
  fallbackRef.value?.select()
}
</script>

<style scoped>
.display-group-card {
  border: 1px solid var(--t-border);
  border-radius: 10px;
  background: var(--el-fill-color-lighter);
}
.display-setting-row {
  display: grid;
  grid-template-columns: 92px minmax(0, 1fr);
  align-items: center;
  gap: 10px;
  padding: 8px 10px;
}
.display-setting-row + .display-setting-row {
  border-top: 1px solid var(--t-border);
}
.display-setting-label {
  display: flex;
  align-items: center;
  gap: 5px;
  min-width: 0;
  font-weight: 600;
  line-height: 1.3;
}
.display-changed-dot {
  width: 7px;
  height: 7px;
  flex-shrink: 0;
  border-radius: 50%;
  background: var(--el-color-primary);
}
.display-reset-count {
  min-width: 20px;
  margin-left: 6px;
  padding: 0 6px;
  border-radius: 999px;
  background: var(--el-color-primary);
  color: #fff;
  font-size: calc(var(--admin-font-reference, 14px) - 2px);
  line-height: 20px;
}
.display-settings-segments :deep(.el-segmented__item) {
  min-width: 0;
  padding-inline: 5px;
}
.display-settings-segments :deep(.el-segmented__item-label) {
  white-space: normal;
  overflow-wrap: anywhere;
  line-height: 1.25;
}
@media (max-width: 420px) {
  .display-setting-row {
    grid-template-columns: minmax(0, 1fr);
    gap: 6px;
  }
}
</style>

<template>
  <section class="mb-4">
    <div v-for="group in groups" :key="group.key" class="mb-3">
      <h3 class="flex items-center gap-1.5 px-1 pb-1.5 text-sm font-semibold text-[var(--t-text-secondary)]">
        <Icon :icon="group.icon" class="w-4 h-4" />
        {{ group.label }}
      </h3>
      <div class="display-group-card">
        <div
          v-for="row in group.rows"
          :key="row.key"
          class="display-setting-row"
          :class="{ 'display-setting-row--slider': row.slider }"
        >
          <div class="display-setting-label" :title="row.hint">
            <span>{{ row.label }}</span>
            <span v-if="row.changed" class="display-changed-dot" title="已修改" />
            <Icon v-if="row.hint" icon="lucide:info" class="w-3.5 h-3.5 shrink-0 text-[var(--t-text-secondary)]" />
          </div>

          <div v-if="row.slider" class="display-slider-ctrl" :class="{ 'is-disabled': row.disabled }">
            <div class="display-slider-head">
              <input
                type="range"
                class="display-range-input"
                :min="row.min"
                :max="row.max"
                :step="row.step"
                :value="row.value"
                :disabled="row.disabled"
                :aria-label="row.label"
                @input="row.set(Number($event.target.value))"
              />
              <button
                type="button"
                class="display-slider-badge"
                :class="{ 'is-modified': row.changed }"
                :disabled="row.disabled || !row.changed"
                :title="row.changed ? '点击恢复 100% 默认' : '当前为默认值'"
                @click="row.set(row.defaultValue)"
              >
                {{ row.value }}%
              </button>
            </div>
            <div class="display-slider-presets">
              <button
                v-for="preset in row.presets"
                :key="preset.value"
                type="button"
                class="display-preset-chip"
                :class="{ 'is-active': row.value === preset.value }"
                :disabled="row.disabled || preset.value > row.max"
                @click="row.set(preset.value)"
              >
                {{ preset.label }}
              </button>
              <span v-if="row.note" class="display-slider-note">{{ row.note }}</span>
            </div>
          </div>

          <el-segmented
            v-else-if="!row.select"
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
      <span class="text-sm text-[var(--t-text-secondary)]">自动保存在当前浏览器</span>
    </div>
  </section>
</template>

<script setup>
import { Icon } from '@iconify/vue'

import useAppStore from '@/admin/store/modules/app.js'
import useSettingsStore from '@/admin/store/modules/settings.js'
import * as nativeFonts from '@/admin/libs/font_settings.js'
import { colorMode } from '@/admin/libs/dark_mode.js'
import * as adminDisplay from '@/admin/libs/display.js'
import { ADMIN_DISPLAY_DEFAULTS, ADMIN_LAYOUT_DEFAULTS } from '@/admin/libs/display_defaults.js'
import * as catalog from '@/shared/libs/display_preferences.js'

const appStore = useAppStore()
const settingsStore = useSettingsStore()
const {
  preferences,
  setPreference,
  resetPreferences,
  contrastEnhanced,
  brightness,
  contrastLevel,
  setBrightness,
  setContrastLevel,
  resetTonalAdjust,
} = adminDisplay.useAdminDisplay()
const DEFAULT_SIZE = ADMIN_LAYOUT_DEFAULTS.size
const DEFAULT_COLOR_MODE = ADMIN_LAYOUT_DEFAULTS.colorMode
const groupIcons = {
  layout: 'lucide:layout-panel-left',
  appearance: 'lucide:palette',
  text: 'lucide:type',
  interaction: 'lucide:mouse-pointer-click',
  reading: 'lucide:book-open',
}
const hints = {
  brightness: '统一压低整屏整体亮度（最低 35% 深夜极暗），卡片、按钮、标签、图表与弹窗同步降亮，无眩光。',
  contrastLevel: '平滑拉开画布、卡片与文字的层次深度，不额外叠加硬边框；增强对比度开启时由无障碍规范接管。',
  fontFamily: '界面、列表中的英文、数字、路径和 ID 都使用此字体。',
  codeFont: '只用于长代码块、代码输入框和编辑器。',
  contrast: '增强对比度会使用实色背景,关闭后恢复所选透明度。',
  interaction: '选择优先时可拖选或双击选词,使用文字旁的复制按钮复制完整值。',
}
const brightnessPresetOptions = [
  { value: 50, label: '50%' },
  { value: 75, label: '75%' },
  { value: 100, label: '100%' },
  { value: 110, label: '110%' },
]
const contrastPresetOptions = [
  { value: 90, label: '90%' },
  { value: 100, label: '100%' },
  { value: 115, label: '115%' },
  { value: 130, label: '130%' },
]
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
  select: options.length > 3,
  hint: hints[key],
  options: options.map((option) => ({
    value: option.value,
    label: option.label,
    style: fontStacks[key]?.[option.value] ? { fontFamily: fontStacks[key][option.value] } : undefined,
  })),
})
const makeSliderRow = ({ key, label, value, defaultValue, min, max, step = 1, presets, set, disabled = false, note = '' }) => ({
  key,
  label,
  value,
  defaultValue,
  min,
  max,
  step,
  presets,
  set,
  slider: true,
  disabled,
  note,
  changed: value !== defaultValue,
  hint: hints[key],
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
            makeSliderRow({
              key: 'brightness',
              label: '护眼亮度',
              value: contrastEnhanced.value ? Math.min(brightness.value, adminDisplay.DEFAULT_ADMIN_BRIGHTNESS) : brightness.value,
              defaultValue: adminDisplay.DEFAULT_ADMIN_BRIGHTNESS,
              min: adminDisplay.ADMIN_BRIGHTNESS_MIN,
              max: contrastEnhanced.value ? adminDisplay.DEFAULT_ADMIN_BRIGHTNESS : adminDisplay.ADMIN_BRIGHTNESS_MAX,
              presets: brightnessPresetOptions,
              set: setBrightness,
              note: contrastEnhanced.value ? '增强对比度下仅支持压暗（≤100%）' : '',
            }),
            makeSliderRow({
              key: 'contrastLevel',
              label: '层次对比',
              value: contrastLevel.value,
              defaultValue: adminDisplay.DEFAULT_ADMIN_CONTRAST,
              min: adminDisplay.ADMIN_CONTRAST_MIN,
              max: adminDisplay.ADMIN_CONTRAST_MAX,
              presets: contrastPresetOptions,
              set: setContrastLevel,
              disabled: contrastEnhanced.value,
              note: contrastEnhanced.value ? '增强对比度已接管' : '',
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
  resetTonalAdjust()
  appStore.setBaseFontSize(nativeFonts.DEFAULT_ADMIN_BASE_FONT_SIZE)
  appStore.setSize(DEFAULT_SIZE)
  settingsStore.changeSetting({ key: 'fontFamily', value: nativeFonts.DEFAULT_ADMIN_FONT_FAMILY })
  colorMode.value = DEFAULT_COLOR_MODE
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
  grid-template-columns: 104px minmax(0, 1fr);
  align-items: center;
  gap: 10px;
  padding: 8px 10px;
}
.display-setting-row--slider {
  align-items: start;
}
.display-setting-row + .display-setting-row {
  border-top: 1px solid var(--t-border);
}
.display-setting-label {
  display: flex;
  align-items: center;
  gap: 4px;
  min-width: 0;
  font-weight: 600;
  line-height: 1.3;
  white-space: nowrap;
  padding-top: 2px;
}
.display-changed-dot {
  width: 7px;
  height: 7px;
  flex-shrink: 0;
  border-radius: 50%;
  background: var(--el-color-primary);
}
.display-slider-ctrl {
  display: flex;
  flex-direction: column;
  gap: 6px;
  min-width: 0;
}
.display-slider-ctrl.is-disabled {
  opacity: 0.55;
}
.display-slider-head {
  display: flex;
  align-items: center;
  gap: 8px;
}
.display-range-input {
  flex: 1 1 auto;
  min-width: 0;
  height: 18px;
  margin: 0;
  accent-color: var(--el-color-primary);
  cursor: pointer;
}
.display-range-input:disabled {
  cursor: not-allowed;
}
.display-slider-badge {
  flex-shrink: 0;
  min-width: 46px;
  padding: 2px 6px;
  border: none;
  border-radius: 6px;
  background: color-mix(in srgb, var(--t-text-primary) 7%, transparent);
  color: var(--t-text-secondary);
  font-size: calc(var(--admin-font-reference, 14px) - 2px);
  font-variant-numeric: tabular-nums;
  line-height: 1.3;
  text-align: center;
  cursor: default;
  transition: background-color 0.15s ease, color 0.15s ease;
}
.display-slider-badge.is-modified:not(:disabled) {
  background: color-mix(in srgb, var(--el-color-primary) 14%, transparent);
  color: var(--el-color-primary);
  font-weight: 600;
  cursor: pointer;
}
.display-slider-badge.is-modified:not(:disabled):hover {
  background: color-mix(in srgb, var(--el-color-primary) 22%, transparent);
}
.display-slider-presets {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 4px;
}
.display-preset-chip {
  padding: 2px 4px;
  border: none;
  border-radius: 6px;
  background: color-mix(in srgb, var(--t-text-primary) 6%, transparent);
  color: var(--t-text-secondary);
  font-size: calc(var(--admin-font-reference, 14px) - 2px);
  font-variant-numeric: tabular-nums;
  line-height: 1.35;
  text-align: center;
  white-space: nowrap;
  cursor: pointer;
  transition: background-color 0.15s ease, color 0.15s ease;
}
.display-slider-note {
  grid-column: 1 / -1;
  font-size: calc(var(--admin-font-reference, 14px) - 2px);
  color: var(--t-text-secondary);
}
.display-preset-chip:hover:not(:disabled) {
  background: color-mix(in srgb, var(--t-text-primary) 11%, transparent);
  color: var(--t-text-primary);
}
.display-preset-chip.is-active {
  background: color-mix(in srgb, var(--el-color-primary) 16%, transparent);
  color: var(--el-color-primary);
  font-weight: 600;
}
.display-preset-chip:disabled {
  cursor: not-allowed;
  opacity: 0.45;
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
  flex: 1 0 auto;
  min-width: 0;
  padding-inline: 6px;
}
.display-settings-segments :deep(.el-segmented__item-label) {
  white-space: nowrap;
  line-height: 1.25;
}
@media (max-width: 420px) {
  .display-setting-row {
    grid-template-columns: minmax(0, 1fr);
    gap: 6px;
  }
}
</style>

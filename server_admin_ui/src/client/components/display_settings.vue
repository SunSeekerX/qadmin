<template>
  <div ref="rootRef" class="relative">
    <button
      ref="triggerRef"
      type="button"
      class="relative h-9 px-3 rounded-full backdrop-blur-xl flex items-center gap-1.5 text-sm cursor-pointer"
      :style="pillStyle"
      :aria-expanded="open"
      aria-haspopup="dialog"
      :aria-controls="panelId"
      @click="toggle"
      @keydown.esc.stop="onEscape"
    >
      <Icon icon="lucide:sliders-horizontal" class="w-4 h-4" />
      <span>{{ t('t_display_settings') }}</span>
      <span v-if="changedCount" class="display-trigger-dot" aria-hidden="true" />
    </button>
    <Teleport to="body">
      <Transition name="display-settings" @after-enter="focusPanel">
        <div
          v-if="open"
          ref="panelRef"
          :id="panelId"
          role="dialog"
          tabindex="-1"
          :aria-label="t('t_display_settings')"
          class="display-panel fixed flex flex-col rounded-2xl shadow-2xl backdrop-blur-xl z-[80] t-text"
          :style="panelStyle"
          @keydown.esc.stop="onEscape"
        >
          <div class="flex items-start justify-between gap-3 px-4 pt-3.5 pb-3 shrink-0">
            <div class="min-w-0">
              <div class="text-base font-semibold">{{ t('t_display_settings') }}</div>
              <div class="flex items-center gap-1 mt-0.5 text-sm text-[var(--stat-green)]">
                <Icon icon="lucide:check" class="w-3.5 h-3.5 shrink-0" />
                {{ t('t_display_autosave') }}
              </div>
            </div>
            <button
              type="button"
              class="t-btn shrink-0 inline-flex items-center gap-1 px-2.5 py-1.5 rounded-lg text-sm cursor-pointer"
              @click="onEscape"
            >
              <Icon icon="lucide:x" class="w-4 h-4" />
              {{ t('t_display_close') }}
            </button>
          </div>
          <div class="min-h-0 overflow-y-auto px-3 pb-3 space-y-3">
            <section v-for="group in groups" :key="group.key">
              <h3 class="flex items-center gap-1.5 px-1 pb-1.5 text-sm font-semibold t-text-muted">
                <Icon :icon="group.icon" class="w-4 h-4" />
                {{ t(`t_display_group_${group.key}`) }}
              </h3>
              <div class="display-group-card">
                <div v-for="row in group.rows" :key="row.key" class="display-setting-row">
                  <div class="display-setting-label" :title="row.hint">
                    <span>{{ t(row.labelKey) }}</span>
                    <span v-if="row.changed" class="display-changed-dot" :title="t('t_display_modified')" />
                    <Icon v-if="row.hint" icon="lucide:info" class="w-3.5 h-3.5 shrink-0 t-text-muted" />
                  </div>
                  <div v-if="row.range" class="display-range-control" :class="{ 'opacity-45': row.disabled }">
                    <div class="display-range-head">
                      <input
                        type="range"
                        class="t-range flex-1 min-w-0"
                        :min="row.min"
                        :max="row.max"
                        :step="row.step || 1"
                        :value="row.value"
                        :disabled="row.disabled"
                        :aria-label="t(row.labelKey)"
                        @input="row.set(Number($event.target.value))"
                      />
                      <button
                        type="button"
                        class="display-range-value tabular-nums"
                        :class="{ 'is-modified': row.changed && !row.disabled }"
                        :disabled="!row.changed || row.disabled"
                        :title="row.changed ? t('t_display_slider_reset') : undefined"
                        @click="row.reset()"
                      >
                        {{ row.value }}%
                      </button>
                    </div>
                    <div v-if="row.presets?.length" class="display-range-presets">
                      <button
                        v-for="preset in row.presets"
                        :key="preset"
                        type="button"
                        class="display-range-preset tabular-nums"
                        :class="{ 'is-active': row.value === preset }"
                        :disabled="row.disabled || preset > row.max"
                        @click="row.set(preset)"
                      >
                        {{ preset }}%
                      </button>
                      <span v-if="row.note" class="display-range-note">{{ row.note }}</span>
                    </div>
                  </div>
                  <SegTabs
                    v-else-if="!row.select"
                    :model-value="row.value"
                    :tabs="row.tabs"
                    block
                    class="display-settings-segments"
                    :aria-label="t(row.labelKey)"
                    @update:model-value="row.set"
                  />
                  <CuteSelect
                    v-else
                    :model-value="row.value"
                    :options="row.options"
                    :label="t(row.labelKey)"
                    panel-class="display-settings-options"
                    @update:model-value="row.set"
                  />
                </div>
              </div>
            </section>
          </div>
          <div
            class="flex flex-wrap items-center justify-between gap-2 px-3 py-2.5 shrink-0 border-t border-[var(--glass-border)]"
          >
            <button
              type="button"
              class="t-btn inline-flex items-center gap-1.5 px-3 py-1.5 rounded-lg text-sm cursor-pointer disabled:opacity-45 disabled:cursor-default"
              :title="t('t_display_defaults')"
              :disabled="!changedCount"
              @click="resetAllDisplay"
            >
              <Icon icon="lucide:rotate-ccw" class="w-4 h-4" />
              {{ t('t_display_reset') }}
              <span v-if="changedCount" class="display-reset-count">{{ changedCount }}</span>
            </button>
            <button
              type="button"
              class="t-btn-primary inline-flex items-center gap-1.5 px-3 py-1.5 rounded-lg text-sm cursor-pointer"
              :title="t('t_display_copy_hint')"
              @click="copySettings"
            >
              <Icon :icon="copied ? 'lucide:check' : 'lucide:copy'" class="w-4 h-4" />
              {{ t(copied ? 't_display_copied' : 't_display_copy') }}
            </button>
            <div
              v-if="copyFallback"
              class="basis-full flex flex-col gap-1.5 text-sm text-[var(--stat-amber)]"
              role="alert"
            >
              <label :for="`${panelId}-copy-fallback`">{{ t('t_display_copy_failed') }}</label>
              <textarea
                :id="`${panelId}-copy-fallback`"
                ref="fallbackRef"
                readonly
                rows="4"
                class="t-input w-full px-3 py-2 rounded-lg text-sm font-mono resize-y"
                :value="copyFallback"
              />
            </div>
          </div>
        </div>
      </Transition>
    </Teleport>
  </div>
</template>

<script setup>
import { computed, nextTick, onMounted, onUnmounted, ref, useId, watch } from 'vue'
import { useI18n } from 'vue-i18n'
import { Icon } from '@iconify/vue'

import { useTheme } from '@/client/theme/index.js'
import { defaultTheme } from '@/client/theme/themes.js'
import * as clientDisplay from '@/client/theme/display.js'
import { useDropdownPlacement } from '@/client/components/use_dropdown_placement.js'
import CuteSelect from '@/client/components/cute_select.vue'
import SegTabs from '@/client/components/seg_tabs.vue'
import { copyTextToClipboard } from '@/shared/libs/clipboard.js'
import * as displayCatalog from '@/shared/libs/display_preferences.js'

const { t } = useI18n()
const { theme, colorMode, setColorMode, themes, currentTheme, setTheme } = useTheme()
const {
  baseFontSize,
  density,
  brightness,
  contrastLevel,
  contrastEnhanced,
  preferences,
  setPreference,
  setBaseFontSize,
  setDensity,
  setBrightness,
  setContrastLevel,
  resetDisplay,
} = clientDisplay.useDisplaySettings()
const DEFAULT_COLOR_MODE = 'light'
const groupIcons = {
  layout: 'lucide:layout-panel-left',
  appearance: 'lucide:palette',
  text: 'lucide:type',
  interaction: 'lucide:mouse-pointer-click',
  reading: 'lucide:book-open',
}
const colorIcons = { auto: 'lucide:monitor', light: 'lucide:sun', dark: 'lucide:moon' }
const hints = {
  brightness: 't_display_brightness_hint',
  contrastLevel: 't_display_contrast_level_hint',
  contrast: 't_display_contrast_hint',
  interaction: 't_display_interaction_hint',
}
const segmentKeys = new Set(['fontSize'])
const makeRow = ({ key, labelKey, value, defaultValue, options, set }) => ({
  key,
  labelKey,
  value,
  set,
  options,
  changed: value !== defaultValue,
  select: options.length > 3 && !segmentKeys.has(key),
  tabs: options.map((option) => ({ key: option.value, label: option.label, icon: option.icon })),
  hint: hints[key] ? t(hints[key]) : undefined,
})
const makeRangeRow = ({ key, labelKey, value, defaultValue, min, max, step = 1, presets, set, disabled = false, note = '' }) => ({
  key,
  labelKey,
  value,
  set,
  reset: () => set(defaultValue),
  changed: value !== defaultValue,
  range: true,
  min,
  max,
  step,
  presets,
  disabled,
  note,
  hint: hints[key] ? t(hints[key]) : undefined,
})
const layoutRows = computed(() => [
  makeRow({
    key: 'theme',
    labelKey: 't_title_select_theme',
    value: currentTheme.value,
    defaultValue: defaultTheme,
    options: Object.entries(themes).map(([value, config]) => ({ value, label: t(config.nameKey) })),
    set: setTheme,
  }),
  makeRow({
    key: 'density',
    labelKey: 't_display_density',
    value: density.value,
    defaultValue: clientDisplay.DEFAULT_CLIENT_DENSITY,
    options: clientDisplay.CLIENT_DENSITIES.map((value) => ({ value, label: t(`t_display_density_${value}`) })),
    set: setDensity,
  }),
  makeRow({
    key: 'fontSize',
    labelKey: 't_display_font_size',
    value: baseFontSize.value,
    defaultValue: clientDisplay.DEFAULT_CLIENT_FONT_SIZE,
    options: clientDisplay.CLIENT_FONT_SIZES.map((value) => ({ value, label: String(value) })),
    set: setBaseFontSize,
  }),
])
const colorRow = computed(() =>
  makeRow({
    key: 'colorMode',
    labelKey: 't_display_color_mode',
    value: colorMode.value,
    defaultValue: DEFAULT_COLOR_MODE,
    options: displayCatalog.COLOR_MODE_OPTIONS.map((option) => ({
      ...option,
      label: t(option.labelKey),
      icon: colorIcons[option.value],
    })),
    set: setColorMode,
  }),
)
const brightnessRow = computed(() =>
  makeRangeRow({
    key: 'brightness',
    labelKey: 't_display_brightness',
    value: contrastEnhanced.value ? Math.min(brightness.value, clientDisplay.DEFAULT_CLIENT_BRIGHTNESS) : brightness.value,
    defaultValue: clientDisplay.DEFAULT_CLIENT_BRIGHTNESS,
    min: clientDisplay.CLIENT_BRIGHTNESS_MIN,
    max: contrastEnhanced.value ? clientDisplay.DEFAULT_CLIENT_BRIGHTNESS : clientDisplay.CLIENT_BRIGHTNESS_MAX,
    step: 1,
    presets: clientDisplay.CLIENT_BRIGHTNESS_PRESETS,
    set: setBrightness,
    note: contrastEnhanced.value ? t('t_display_brightness_enhanced_note') : '',
  }),
)
const contrastLevelRow = computed(() =>
  makeRangeRow({
    key: 'contrastLevel',
    labelKey: 't_display_contrast_level',
    value: contrastLevel.value,
    defaultValue: clientDisplay.DEFAULT_CLIENT_CONTRAST,
    min: clientDisplay.CLIENT_CONTRAST_MIN,
    max: clientDisplay.CLIENT_CONTRAST_MAX,
    step: 1,
    presets: clientDisplay.CLIENT_CONTRAST_PRESETS,
    set: setContrastLevel,
    disabled: contrastEnhanced.value,
  }),
)
const fieldRow = (field) =>
  makeRow({
    key: field.key,
    labelKey: `t_display_${field.key}`,
    value: preferences[field.key],
    defaultValue: clientDisplay.CLIENT_DISPLAY_DEFAULTS[field.key] ?? field.default,
    options: field.options.map((option) => ({ ...option, label: t(option.labelKey) })),
    set: (value) => setPreference(field.key, value),
  })
const groups = computed(() => [
  { key: 'layout', icon: groupIcons.layout, rows: layoutRows.value },
  ...displayCatalog.DISPLAY_GROUPS.map((group) => ({
    key: group.key,
    icon: groupIcons[group.key],
    rows: [
      ...(group.key === 'appearance' ? [colorRow.value, brightnessRow.value, contrastLevelRow.value] : []),
      ...displayCatalog.DISPLAY_FIELDS.filter((field) => field.group === group.key).map(fieldRow),
    ],
  })),
])
const changedCount = computed(() =>
  groups.value.reduce((count, group) => count + group.rows.filter((row) => row.changed).length, 0),
)
const resetAllDisplay = () => {
  resetDisplay()
  setTheme(defaultTheme)
  setColorMode(DEFAULT_COLOR_MODE)
}
const copyFallback = ref('')
const copied = ref(false)
const fallbackRef = ref(null)
const copySettings = async () => {
  const text = JSON.stringify(
    {
      theme: currentTheme.value,
      baseFontSize: baseFontSize.value,
      density: density.value,
      brightness: brightness.value,
      contrastLevel: contrastLevel.value,
      colorMode: colorMode.value,
      ...preferences,
    },
    null,
    2,
  )
  copyFallback.value = ''
  copied.value = false
  try {
    await copyTextToClipboard(text)
    copied.value = true
  } catch (error) {
    console.error('[display_settings] copy failed', error)
    copyFallback.value = text
    await nextTick()
    fallbackRef.value?.focus()
    fallbackRef.value?.select()
  }
}
const open = ref(false)
const rootRef = ref(null)
const panelRef = ref(null)
const panelId = useId()
const triggerRef = ref(null)
const { placeUp, maxHeight, alignLeft, maxWidth, fixedPosition, measure } = useDropdownPlacement(open, triggerRef)
const pillStyle = computed(() => ({
  background: theme.value.glassBg,
  border: `1px solid ${theme.value.glassBorder}`,
  color: theme.value.textSecondary,
}))
const panelStyle = computed(() => ({
  ...fixedPosition.value,
  background: 'var(--glass-bg-dialog, var(--glass-bg))',
  border: '1px solid var(--glass-border)',
  width: `min(440px, ${maxWidth.value}px)`,
  maxHeight: `${maxHeight.value}px`,
  overflow: 'hidden',
  transformOrigin: `${alignLeft.value ? 'left' : 'right'} ${placeUp.value ? 'bottom' : 'top'}`,
  '--display-menu-enter-y': placeUp.value ? '8px' : '-8px',
}))
watch(open, (value) => {
  if (!value) {
    copyFallback.value = ''
    copied.value = false
  }
})
const toggle = () => {
  if (!open.value) measure()
  open.value = !open.value
}
const close = () => {
  open.value = false
}
const focusPanel = () => {
  if (open.value) panelRef.value?.focus({ preventScroll: true })
}
const onEscape = () => {
  close()
  triggerRef.value?.focus({ preventScroll: true })
}
const onOutside = (event) => {
  if (event.target.closest('.display-settings-options')) return
  if (!rootRef.value?.contains(event.target) && !panelRef.value?.contains(event.target)) close()
}
const onKeyDown = (event) => {
  if (open.value && event.key === 'Escape') onEscape()
}
onMounted(() => {
  document.addEventListener('pointerdown', onOutside)
  document.addEventListener('keydown', onKeyDown)
})
onUnmounted(() => {
  document.removeEventListener('pointerdown', onOutside)
  document.removeEventListener('keydown', onKeyDown)
})
</script>

<style scoped>
.display-trigger-dot {
  position: absolute;
  top: 4px;
  right: 6px;
  width: 7px;
  height: 7px;
  border-radius: 50%;
  background: var(--accent);
}
.display-panel {
  font-size: var(--client-base-font-size);
}
.display-group-card {
  border: 1px solid var(--glass-border);
  border-radius: 12px;
  background: var(--card-item-bg);
}
.display-setting-row {
  display: grid;
  grid-template-columns: 96px minmax(0, 1fr);
  align-items: center;
  gap: 10px;
  padding: 8px 10px;
}
.display-setting-row + .display-setting-row {
  border-top: 1px solid var(--glass-border);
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
  background: var(--accent);
}
.display-reset-count {
  min-width: 20px;
  padding: 0 6px;
  border-radius: 999px;
  background: var(--accent);
  color: #fff;
  font-size: 12px;
  line-height: 20px;
  text-align: center;
}
.display-settings-segments {
  min-width: 0;
  padding: 3px !important;
  gap: 2px !important;
  overflow-x: auto;
  scrollbar-width: none;
}
.display-settings-segments::-webkit-scrollbar {
  display: none;
}
.display-settings-segments :deep(button) {
  flex: 1 0 auto !important;
  min-width: 0;
  gap: 4px !important;
  padding: 5px 6px !important;
  font-size: var(--client-base-font-size) !important;
  line-height: 1.25;
  white-space: nowrap !important;
}
.display-settings-segments :deep(button svg) {
  width: 14px !important;
  height: 14px !important;
  flex-shrink: 0;
}
.display-range-control {
  display: flex;
  flex-direction: column;
  gap: 6px;
  min-width: 0;
}
.display-range-head {
  display: flex;
  align-items: center;
  gap: 8px;
  min-width: 0;
}
.display-range-value {
  min-width: 46px;
  height: 24px;
  padding: 0 6px;
  border: none;
  border-radius: 6px;
  background: color-mix(in srgb, var(--text-primary) 7%, transparent);
  color: var(--text-secondary);
  font-size: 12px;
  font-weight: 600;
  line-height: 24px;
  text-align: center;
  flex-shrink: 0;
  cursor: default;
  transition:
    background-color 0.14s ease,
    color 0.14s ease;
}
.display-range-value.is-modified {
  background: color-mix(in srgb, var(--accent) 14%, transparent);
  color: var(--btn-active-color);
  cursor: pointer;
}
.display-range-value.is-modified:hover {
  background: color-mix(in srgb, var(--accent) 22%, transparent);
}
.display-range-presets {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 4px;
}
.display-range-preset {
  height: 22px;
  padding: 0 4px;
  border: none;
  border-radius: 6px;
  background: transparent;
  color: var(--text-muted);
  font-size: 11px;
  font-weight: 500;
  cursor: pointer;
  transition:
    background-color 0.14s ease,
    color 0.14s ease;
}
.display-range-preset:hover:not(:disabled):not(.is-active) {
  background: color-mix(in srgb, var(--text-primary) 6%, transparent);
  color: var(--text-primary);
}
.display-range-preset.is-active {
  background: color-mix(in srgb, var(--accent) 12%, transparent);
  color: var(--btn-active-color);
  font-weight: 600;
}
.display-range-preset:disabled {
  cursor: not-allowed;
  opacity: 0.45;
}
.display-range-note {
  grid-column: 1 / -1;
  font-size: 11px;
  line-height: 1.35;
  color: var(--text-muted);
}
@media (max-width: 639px) {
  .display-setting-row {
    grid-template-columns: minmax(0, 1fr);
    gap: 6px;
  }
}
.display-settings-enter-active {
  transition:
    opacity 180ms ease-out,
    transform 260ms cubic-bezier(0.22, 1, 0.36, 1);
}
.display-settings-leave-active {
  transition:
    opacity 140ms ease-in,
    transform 180ms cubic-bezier(0.4, 0, 1, 1);
  pointer-events: none;
}
.display-settings-enter-from,
.display-settings-leave-to {
  opacity: 0;
  transform: translateY(var(--display-menu-enter-y)) scale(0.97);
}
@media (prefers-reduced-motion: reduce) {
  .display-settings-enter-active,
  .display-settings-leave-active {
    transition: none;
  }
  .display-settings-enter-from,
  .display-settings-leave-to {
    transform: none;
  }
}
</style>

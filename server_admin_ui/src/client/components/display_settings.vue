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
                  <SegTabs
                    v-if="!row.select"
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
import {
  useDisplaySettings,
  CLIENT_DENSITIES,
  CLIENT_FONT_SIZES,
  DEFAULT_CLIENT_FONT_SIZE,
  DEFAULT_CLIENT_DENSITY,
} from '@/client/theme/display.js'
import { useDropdownPlacement } from '@/client/components/use_dropdown_placement.js'
import CuteSelect from '@/client/components/cute_select.vue'
import SegTabs from '@/client/components/seg_tabs.vue'
import { copyTextToClipboard } from '@/shared/libs/clipboard.js'
import * as displayCatalog from '@/shared/libs/display_preferences.js'

const { t } = useI18n()
const { theme, colorMode, setColorMode, themes, currentTheme, setTheme } = useTheme()
const { baseFontSize, density, preferences, setPreference, setBaseFontSize, setDensity, resetDisplay } =
  useDisplaySettings()
const DEFAULT_COLOR_MODE = 'light'
const groupIcons = {
  layout: 'lucide:layout-panel-left',
  appearance: 'lucide:palette',
  text: 'lucide:type',
  interaction: 'lucide:mouse-pointer-click',
  reading: 'lucide:book-open',
}
const colorIcons = { auto: 'lucide:monitor', light: 'lucide:sun', dark: 'lucide:moon' }
const hints = { contrast: 't_display_contrast_hint', interaction: 't_display_interaction_hint' }
// 选项不超过 3 个平铺点选; 字号挡位固定且短, 同样平铺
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
    defaultValue: DEFAULT_CLIENT_DENSITY,
    options: CLIENT_DENSITIES.map((value) => ({ value, label: t(`t_display_density_${value}`) })),
    set: setDensity,
  }),
  makeRow({
    key: 'fontSize',
    labelKey: 't_display_font_size',
    value: baseFontSize.value,
    defaultValue: DEFAULT_CLIENT_FONT_SIZE,
    options: CLIENT_FONT_SIZES.map((value) => ({ value, label: String(value) })),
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
const fieldRow = (field) =>
  makeRow({
    key: field.key,
    labelKey: `t_display_${field.key}`,
    value: preferences[field.key],
    defaultValue: field.default,
    options: field.options.map((option) => ({ ...option, label: t(option.labelKey) })),
    set: (value) => setPreference(field.key, value),
  })
const groups = computed(() => [
  { key: 'layout', icon: groupIcons.layout, rows: layoutRows.value },
  ...displayCatalog.DISPLAY_GROUPS.map((group) => ({
    key: group.key,
    icon: groupIcons[group.key],
    rows: [
      ...(group.key === 'appearance' ? [colorRow.value] : []),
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
// 复制完整设置快照, 便于反馈或设为默认; 剪贴板被拒时给出已选中文本供手动复制
const copySettings = async () => {
  const text = JSON.stringify(
    {
      theme: currentTheme.value,
      baseFontSize: baseFontSize.value,
      density: density.value,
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
}
.display-settings-segments :deep(button) {
  min-width: 0;
  padding: 5px 6px !important;
  font-size: var(--client-base-font-size) !important;
  line-height: 1.25;
  white-space: normal;
  overflow-wrap: anywhere;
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

<template>
  <div ref="rootRef" class="relative">
    <button
      ref="triggerRef"
      type="button"
      class="h-9 px-3 rounded-full backdrop-blur-xl flex items-center gap-1.5 text-sm cursor-pointer"
      :style="pillStyle"
      :aria-expanded="open"
      aria-haspopup="dialog"
      :aria-controls="panelId"
      @click="toggle"
      @keydown.esc.stop="onEscape"
    >
      <Icon icon="lucide:sliders-horizontal" class="w-4 h-4" />
      <span>{{ t('t_display_settings') }}</span>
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
          class="fixed flex flex-col rounded-xl shadow-xl backdrop-blur-xl z-[80] t-text"
          :style="panelStyle"
          @keydown.esc.stop="onEscape"
        >
          <div class="flex items-center justify-between gap-2 px-3 py-2 shrink-0 border-b border-[var(--glass-border)]">
            <span class="font-semibold">{{ t('t_display_settings') }}</span>
            <button type="button" class="t-btn px-2 py-1 rounded-lg text-sm cursor-pointer" @click="onEscape">
              {{ t('t_display_close') }}
            </button>
          </div>
          <div class="min-h-0 overflow-y-auto px-3 py-2 space-y-1.5">
            <div class="display-setting-row">
              <span>{{ t('t_title_select_theme') }}</span>
              <CuteSelect :model-value="currentTheme" :options="themeOptions" searchable :label="t('t_title_select_theme')" panel-class="display-settings-options" @update:model-value="setTheme" />
            </div>
            <div class="display-setting-row">
              <span>{{ t('t_display_density') }}</span>
              <SegTabs
                :model-value="density"
                :tabs="toTabs(densityOptions)"
                block
                class="display-settings-segments"
                :aria-label="t('t_display_density')"
                @update:model-value="setDensity"
              />
            </div>
            <div class="display-setting-row">
              <span>{{ t('t_display_font_size') }}</span>
              <CuteSelect
                :model-value="baseFontSize"
                :options="fontOptions"
                searchable
                :label="t('t_display_font_size')"
                panel-class="display-settings-options"
                @update:model-value="setBaseFontSize"
              />
            </div>
            <div class="display-setting-row">
              <span>{{ t('t_display_color_mode') }}</span>
              <SegTabs
                :model-value="colorMode"
                :tabs="toTabs(colorOptions)"
                block
                class="display-settings-segments"
                :aria-label="t('t_display_color_mode')"
                @update:model-value="setColorMode"
              />
            </div>
            <section
              v-for="group in DISPLAY_GROUPS"
              :key="group.key"
              class="pt-1 border-t border-[var(--glass-border)]"
            >
              <h3 class="text-sm font-semibold my-1">{{ t(`t_display_group_${group.key}`) }}</h3>
              <div
                v-for="field in fieldsForGroup(group.key)"
                :key="field.key"
                class="display-setting-row mb-1.5 last:mb-0"
              >
                <span :title="fieldHint(field.key)">{{ t(`t_display_${field.key}`) }}</span>
                <SegTabs
                  v-if="field.options.length <= 3"
                  :model-value="preferences[field.key]"
                  :tabs="toTabs(fieldOptions(field))"
                  block
                  class="display-settings-segments"
                  :aria-label="t(`t_display_${field.key}`)"
                  @update:model-value="(value) => setPreference(field.key, value)"
                />
                <CuteSelect
                  v-else
                  :model-value="preferences[field.key]"
                  :options="fieldOptions(field)"
                  searchable
                  :label="t(`t_display_${field.key}`)"
                  panel-class="display-settings-options"
                  @update:model-value="(value) => setPreference(field.key, value)"
                />
              </div>
            </section>
          </div>
          <div class="flex items-center gap-2 px-3 py-2 shrink-0 border-t border-[var(--glass-border)]">
            <button
              type="button"
              class="t-btn shrink-0 px-2 py-1 rounded-lg text-sm cursor-pointer"
              :title="t('t_display_defaults')"
              @click="resetAllDisplay"
            >
              {{ t('t_display_reset') }}
            </button>
            <span class="text-sm t-text-muted">{{ t('t_display_autosave') }}</span>
          </div>
        </div>
      </Transition>
    </Teleport>
  </div>
</template>

<script setup>
import { computed, onMounted, onUnmounted, ref, useId } from 'vue'
import { useI18n } from 'vue-i18n'
import { Icon } from '@iconify/vue'

import { useTheme } from '@/client/theme/index.js'
import { defaultTheme } from '@/client/theme/themes.js'
import { useDisplaySettings, CLIENT_DENSITIES, CLIENT_FONT_SIZES } from '@/client/theme/display.js'
import { useDropdownPlacement } from '@/client/components/use_dropdown_placement.js'
import CuteSelect from '@/client/components/cute_select.vue'
import SegTabs from '@/client/components/seg_tabs.vue'
import * as displayCatalog from '@/shared/libs/display_preferences.js'

const { t } = useI18n()
const { theme, colorMode, setColorMode, themes, currentTheme, setTheme } = useTheme()
const themeOptions = computed(() => Object.entries(themes).map(([value, config]) => ({ value, label: t(config.nameKey) })))
const { baseFontSize, density, preferences, setPreference, setBaseFontSize, setDensity, resetDisplay } =
  useDisplaySettings()
const DISPLAY_GROUPS = displayCatalog.DISPLAY_GROUPS
const densityOptions = computed(() =>
  CLIENT_DENSITIES.map((value) => ({ value, label: t(`t_display_density_${value}`) })),
)
const fontOptions = CLIENT_FONT_SIZES.map((value) => ({ value, label: `${value}px` }))
const colorOptions = computed(() =>
  displayCatalog.COLOR_MODE_OPTIONS.map((option) => ({ ...option, label: t(option.labelKey) })),
)
const fieldsForGroup = (group) => displayCatalog.DISPLAY_FIELDS.filter((field) => field.group === group)
const fieldOptions = (field) => field.options.map((option) => ({ ...option, label: t(option.labelKey) }))
const toTabs = (options) => options.map((option) => ({ key: option.value, label: option.label }))
const fieldHint = (key) =>
  key === 'contrast'
    ? t('t_display_contrast_hint')
    : key === 'interaction'
      ? t('t_display_interaction_hint')
      : undefined
const resetAllDisplay = () => {
  resetDisplay()
  setTheme(defaultTheme)
  setColorMode('light')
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
  width: `min(400px, ${maxWidth.value}px)`,
  maxHeight: `${maxHeight.value}px`,
  overflow: 'hidden',
  transformOrigin: `${alignLeft.value ? 'left' : 'right'} ${placeUp.value ? 'bottom' : 'top'}`,
  '--display-menu-enter-y': placeUp.value ? '8px' : '-8px',
}))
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
.display-setting-row {
  display: grid;
  grid-template-columns: 88px minmax(0, 1fr);
  align-items: center;
  gap: 6px;
  font-size: var(--client-base-font-size);
}
.display-settings-segments {
  min-width: 0;
  padding: 3px !important;
  gap: 2px !important;
}
.display-settings-segments :deep(button) {
  min-width: 0;
  padding: 4px 6px !important;
  font-size: var(--client-base-font-size) !important;
  line-height: 1.25;
  white-space: normal;
  overflow-wrap: anywhere;
}
@media (max-width: 360px) {
  .display-setting-row {
    grid-template-columns: 72px minmax(0, 1fr);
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

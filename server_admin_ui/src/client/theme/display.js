import { computed, readonly, ref } from 'vue'

import { storage, ClientDisplayKeys } from '@/shared/libs/storage/index.js'
import { DISPLAY_DEFAULTS } from '@/shared/libs/display_preferences.js'
import { createDisplayPreferences } from '@/shared/libs/use_display_preferences.js'
import {
  THEME_BRIGHTNESS_MIN,
  THEME_BRIGHTNESS_MAX,
  DEFAULT_THEME_BRIGHTNESS,
  THEME_BRIGHTNESS_PRESETS,
  THEME_CONTRAST_MIN,
  THEME_CONTRAST_MAX,
  DEFAULT_THEME_CONTRAST,
  THEME_CONTRAST_PRESETS,
  normalizeThemeBrightness,
  normalizeThemeContrast,
} from '@/shared/libs/theme_tonal_adjust.js'

// DEC_20260920_171743 客户端开放 12px 基准字号.
export const CLIENT_FONT_SIZES = Object.freeze([12, 14, 15, 16, 17, 18])
export const CLIENT_DENSITIES = Object.freeze(['compact', 'standard', 'comfortable'])
export const CLIENT_BRIGHTNESS_MIN = THEME_BRIGHTNESS_MIN
export const CLIENT_BRIGHTNESS_MAX = THEME_BRIGHTNESS_MAX
export const CLIENT_BRIGHTNESS_PRESETS = THEME_BRIGHTNESS_PRESETS
export const CLIENT_CONTRAST_MIN = THEME_CONTRAST_MIN
export const CLIENT_CONTRAST_MAX = THEME_CONTRAST_MAX
export const CLIENT_CONTRAST_PRESETS = THEME_CONTRAST_PRESETS
export const DEFAULT_CLIENT_FONT_SIZE = 14
export const DEFAULT_CLIENT_DENSITY = 'standard'
export const DEFAULT_CLIENT_BRIGHTNESS = DEFAULT_THEME_BRIGHTNESS
export const DEFAULT_CLIENT_CONTRAST = DEFAULT_THEME_CONTRAST
export const CLIENT_DISPLAY_DEFAULTS = Object.freeze({
  ...DISPLAY_DEFAULTS,
  fontWeight: 'theme',
  textShadow: 'off',
})

const densityOffsets = {
  compact: { spacing: -4, control: -8, scale: 0.5, radius: 0.6, border: 0.75, shadow: 0.6 },
  standard: { spacing: -2, control: -4, scale: 2 / 3, radius: 0.85, border: 1, shadow: 0.85 },
  comfortable: { spacing: 0, control: 0, scale: 5 / 6, radius: 1, border: 1, shadow: 1 },
}
const normalizeFontSize = (value) => (CLIENT_FONT_SIZES.includes(value) ? value : DEFAULT_CLIENT_FONT_SIZE)
const normalizeDensity = (value) => (CLIENT_DENSITIES.includes(value) ? value : DEFAULT_CLIENT_DENSITY)

const baseFontSize = ref(normalizeFontSize(storage.get(ClientDisplayKeys.baseFontSize, DEFAULT_CLIENT_FONT_SIZE)))
const density = ref(normalizeDensity(storage.get(ClientDisplayKeys.displayDensity, DEFAULT_CLIENT_DENSITY)))
const brightness = ref(normalizeThemeBrightness(storage.get(ClientDisplayKeys.themeBrightness, DEFAULT_CLIENT_BRIGHTNESS)))
const contrastLevel = ref(normalizeThemeContrast(storage.get(ClientDisplayKeys.themeContrast, DEFAULT_CLIENT_CONTRAST)))
const preferences = createDisplayPreferences(ClientDisplayKeys.preferences, CLIENT_DISPLAY_DEFAULTS)
const displayRevision = computed(
  () =>
    `${baseFontSize.value}:${density.value}:${preferences.systemDark.value}:${preferences.contrastEnhanced.value}:${preferences.transparency.value}:${JSON.stringify(preferences.preferences)}`,
)
const displayVars = computed(() => ({
  '--client-base-font-size': `${baseFontSize.value}px`,
  '--client-font-offset': `${baseFontSize.value - DEFAULT_CLIENT_FONT_SIZE}px`,
  '--client-spacing-offset': `${densityOffsets[density.value].spacing}px`,
  '--client-control-size-offset': `${densityOffsets[density.value].control}px`,
  '--client-spacing-scale': String(densityOffsets[density.value].scale),
  '--client-radius-scale': String(densityOffsets[density.value].radius),
  '--client-border-scale': String(densityOffsets[density.value].border),
  '--client-shadow-scale': String(densityOffsets[density.value].shadow),
}))

const setBaseFontSize = (value) => {
  baseFontSize.value = normalizeFontSize(value)
  storage.set(ClientDisplayKeys.baseFontSize, baseFontSize.value)
}
const setDensity = (value) => {
  density.value = normalizeDensity(value)
  storage.set(ClientDisplayKeys.displayDensity, density.value)
}
const setBrightness = (value) => {
  const next = normalizeThemeBrightness(value)
  if (brightness.value === next) return
  brightness.value = next
  storage.set(ClientDisplayKeys.themeBrightness, next)
}
const setContrastLevel = (value) => {
  const next = normalizeThemeContrast(value)
  if (contrastLevel.value === next) return
  contrastLevel.value = next
  storage.set(ClientDisplayKeys.themeContrast, next)
}
const resetDisplay = () => {
  setBaseFontSize(DEFAULT_CLIENT_FONT_SIZE)
  setDensity(DEFAULT_CLIENT_DENSITY)
  setBrightness(DEFAULT_CLIENT_BRIGHTNESS)
  setContrastLevel(DEFAULT_CLIENT_CONTRAST)
  preferences.resetPreferences()
}

export const useDisplaySettings = () => ({
  ...preferences,
  baseFontSize: readonly(baseFontSize),
  density: readonly(density),
  brightness: readonly(brightness),
  contrastLevel: readonly(contrastLevel),
  displayVars,
  displayRevision,
  setBaseFontSize,
  setDensity,
  setBrightness,
  setContrastLevel,
  resetDisplay,
})

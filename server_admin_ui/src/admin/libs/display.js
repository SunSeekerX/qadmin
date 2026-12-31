import { readonly, ref } from 'vue'

import { ADMIN_DISPLAY_DEFAULTS } from '@/admin/libs/display_defaults.js'
import { createDisplayPreferences } from '@/shared/libs/use_display_preferences.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'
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

export const ADMIN_BRIGHTNESS_MIN = THEME_BRIGHTNESS_MIN
export const ADMIN_BRIGHTNESS_MAX = THEME_BRIGHTNESS_MAX
export const DEFAULT_ADMIN_BRIGHTNESS = DEFAULT_THEME_BRIGHTNESS
export const ADMIN_BRIGHTNESS_PRESETS = THEME_BRIGHTNESS_PRESETS
export const ADMIN_CONTRAST_MIN = THEME_CONTRAST_MIN
export const ADMIN_CONTRAST_MAX = THEME_CONTRAST_MAX
export const DEFAULT_ADMIN_CONTRAST = DEFAULT_THEME_CONTRAST
export const ADMIN_CONTRAST_PRESETS = THEME_CONTRAST_PRESETS

const baseDisplay = createDisplayPreferences(SysKeys.displayPreferences, ADMIN_DISPLAY_DEFAULTS)
const brightness = ref(normalizeThemeBrightness(storage.get(SysKeys.themeBrightness, DEFAULT_ADMIN_BRIGHTNESS)))
const contrastLevel = ref(normalizeThemeContrast(storage.get(SysKeys.themeContrast, DEFAULT_ADMIN_CONTRAST)))

const setBrightness = (value) => {
  const next = normalizeThemeBrightness(value)
  if (brightness.value === next) return
  brightness.value = next
  storage.set(SysKeys.themeBrightness, next)
}

const setContrastLevel = (value) => {
  const next = normalizeThemeContrast(value)
  if (contrastLevel.value === next) return
  contrastLevel.value = next
  storage.set(SysKeys.themeContrast, next)
}

const resetTonalAdjust = () => {
  setBrightness(DEFAULT_ADMIN_BRIGHTNESS)
  setContrastLevel(DEFAULT_ADMIN_CONTRAST)
}

const display = {
  ...baseDisplay,
  brightness: readonly(brightness),
  contrastLevel: readonly(contrastLevel),
  setBrightness,
  setContrastLevel,
  resetTonalAdjust,
}

export const useAdminDisplay = () => display

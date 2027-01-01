import { ADMIN_DISPLAY_DEFAULTS } from '@/admin/libs/display_defaults.js'
import { createDisplayPreferences, createTonalAdjust } from '@/shared/libs/use_display_preferences.js'
import { SysKeys } from '@/shared/libs/storage/index.js'
import {
  THEME_BRIGHTNESS_MIN,
  THEME_BRIGHTNESS_MAX,
  DEFAULT_THEME_BRIGHTNESS,
  THEME_BRIGHTNESS_PRESETS,
  THEME_CONTRAST_MIN,
  THEME_CONTRAST_MAX,
  DEFAULT_THEME_CONTRAST,
  THEME_CONTRAST_PRESETS,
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
const tonal = createTonalAdjust(SysKeys.themeBrightness, SysKeys.themeContrast)

const display = {
  ...baseDisplay,
  ...tonal,
}

export const useAdminDisplay = () => display

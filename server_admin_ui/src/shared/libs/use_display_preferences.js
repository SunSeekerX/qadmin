import { computed, onUnmounted, reactive, readonly, ref, unref, watchEffect } from 'vue'
import { useMediaQuery } from '@vueuse/core'

import { storage } from '@/shared/libs/storage/index.js'
import * as displayCatalog from '@/shared/libs/display_preferences.js'
import {
  DEFAULT_THEME_BRIGHTNESS,
  DEFAULT_THEME_CONTRAST,
  normalizeThemeBrightness,
  normalizeThemeContrast,
} from '@/shared/libs/theme_tonal_adjust.js'
import '@/shared/styles/display_preferences.css'

export const createTonalAdjust = (brightnessKey, contrastKey) => {
  const brightness = ref(normalizeThemeBrightness(storage.get(brightnessKey, DEFAULT_THEME_BRIGHTNESS)))
  const contrastLevel = ref(normalizeThemeContrast(storage.get(contrastKey, DEFAULT_THEME_CONTRAST)))

  const setBrightness = (value) => {
    const next = normalizeThemeBrightness(value)
    if (brightness.value === next) return
    brightness.value = next
    storage.set(brightnessKey, next)
  }

  const setContrastLevel = (value) => {
    const next = normalizeThemeContrast(value)
    if (contrastLevel.value === next) return
    contrastLevel.value = next
    storage.set(contrastKey, next)
  }

  const resetTonalAdjust = () => {
    setBrightness(DEFAULT_THEME_BRIGHTNESS)
    setContrastLevel(DEFAULT_THEME_CONTRAST)
  }

  return {
    brightness: readonly(brightness),
    contrastLevel: readonly(contrastLevel),
    setBrightness,
    setContrastLevel,
    resetTonalAdjust,
  }
}

export const createDisplayPreferences = (storageKey, defaults = displayCatalog.DISPLAY_DEFAULTS) => {
  const preferences = reactive(displayCatalog.normalizeDisplayPreferences(storage.get(storageKey, defaults), defaults))
  const systemDark = useMediaQuery('(prefers-color-scheme: dark)')
  const systemContrast = useMediaQuery('(prefers-contrast: more)')
  const systemMotion = useMediaQuery('(prefers-reduced-motion: reduce)')
  const systemTransparency = useMediaQuery('(prefers-reduced-transparency: reduce)')
  const systemForcedColors = useMediaQuery('(forced-colors: active)')
  const contrastEnhanced = computed(
    () =>
      preferences.contrast === 'enhanced' ||
      (preferences.contrast === 'system' && (systemContrast.value || systemForcedColors.value)),
  )
  const reducedMotion = computed(() => preferences.motion === 'reduced' || systemMotion.value)
  const transparency = computed(() => {
    if (contrastEnhanced.value) return 'solid'
    if (preferences.transparency === 'system') return systemTransparency.value ? 'reduced' : 'theme'
    return preferences.transparency
  })
  const setPreference = (key, value) => {
    const field = displayCatalog.DISPLAY_FIELDS.find((item) => item.key === key)
    if (!field || !field.options.some((item) => item.value === value)) return
    preferences[key] = value
    storage.set(storageKey, { ...preferences })
  }
  const resetPreferences = () => {
    Object.assign(preferences, defaults)
    storage.remove(storageKey)
  }
  return {
    preferences: readonly(preferences),
    setPreference,
    resetPreferences,
    contrastEnhanced,
    reducedMotion,
    transparency,
    systemDark,
  }
}

export const useDisplayRoot = (scope, display, dark) => {
  const root = document.documentElement
  const attributeNames = [
    'scope',
    'dark',
    'contrast',
    'transparency',
    'motion',
    ...displayCatalog.DISPLAY_FIELDS.map((field) => field.key.replace(/[A-Z]/g, (letter) => `-${letter.toLowerCase()}`)),
  ]
  const variableNames = []
  watchEffect(() => {
    const prefs = display.preferences
    const attributes = {
      scope,
      dark: String(unref(dark)),
      ...Object.fromEntries(
        displayCatalog.DISPLAY_FIELDS.map((field) => [
          field.key.replace(/[A-Z]/g, (letter) => `-${letter.toLowerCase()}`),
          prefs[field.key],
        ]),
      ),
      contrast: display.contrastEnhanced.value ? 'enhanced' : 'standard',
      transparency: display.transparency.value,
      motion: display.reducedMotion.value ? 'reduced' : 'system',
    }
    for (const [key, value] of Object.entries(attributes)) root.setAttribute(`data-display-${key}`, value)
    const palette = displayCatalog.getDisplayPalette(unref(dark))
    const variables = Object.fromEntries(
      Object.entries(palette).map(([key, value]) => [
        `--display-${key.replace(/[A-Z]/g, (letter) => `-${letter.toLowerCase()}`)}`,
        value,
      ]),
    )
    variables['--display-panel-bg'] =
      display.transparency.value === 'reduced' ? `${palette.surface}f5` : palette.surface
    if (scope === 'client' && prefs.fontFamily !== 'theme') variables['--t-font-family'] = displayCatalog.DISPLAY_FONT_FAMILIES[prefs.fontFamily]
    variables['--t-font-mono'] = displayCatalog.DISPLAY_CODE_FONTS[prefs.codeFont === 'theme' ? displayCatalog.DISPLAY_DEFAULTS.codeFont : prefs.codeFont]
    if (prefs.fontWeight !== 'theme') variables['--display-font-weight'] = prefs.fontWeight
    if (prefs.lineHeight !== 'theme') variables['--display-line-height'] = prefs.lineHeight
    for (const key of variableNames) if (!(key in variables)) root.style.removeProperty(key)
    variableNames.splice(0, variableNames.length, ...Object.keys(variables))
    for (const [key, value] of Object.entries(variables)) root.style.setProperty(key, value)
  })
  onUnmounted(() => {
    for (const name of attributeNames) root.removeAttribute(`data-display-${name}`)
    for (const key of variableNames) root.style.removeProperty(key)
  })
}

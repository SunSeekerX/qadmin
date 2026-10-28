import { computed, readonly, ref } from 'vue'

import { storage, ClientDisplayKeys } from '@/shared/libs/storage/index.js'
import { createDisplayPreferences } from '@/shared/libs/use_display_preferences.js'

// DEC_20260920_171743 客户端开放 12px 基准字号.
export const CLIENT_FONT_SIZES = Object.freeze([12, 14, 15, 16, 17, 18])
export const CLIENT_DENSITIES = Object.freeze(['compact', 'standard', 'comfortable'])
export const DEFAULT_CLIENT_FONT_SIZE = 14
export const DEFAULT_CLIENT_DENSITY = 'standard'

const densityOffsets = {
  compact: { spacing: -4, control: -8, scale: 0.5, radius: 0.6, border: 0.75, shadow: 0.6 },
  standard: { spacing: -2, control: -4, scale: 2 / 3, radius: 0.85, border: 1, shadow: 0.85 },
  comfortable: { spacing: 0, control: 0, scale: 5 / 6, radius: 1, border: 1, shadow: 1 },
}
const normalizeFontSize = (value) => (CLIENT_FONT_SIZES.includes(value) ? value : DEFAULT_CLIENT_FONT_SIZE)
const normalizeDensity = (value) => (CLIENT_DENSITIES.includes(value) ? value : DEFAULT_CLIENT_DENSITY)

const baseFontSize = ref(normalizeFontSize(storage.get(ClientDisplayKeys.baseFontSize, DEFAULT_CLIENT_FONT_SIZE)))
const density = ref(normalizeDensity(storage.get(ClientDisplayKeys.displayDensity, DEFAULT_CLIENT_DENSITY)))
const preferences = createDisplayPreferences(ClientDisplayKeys.displayPreferences)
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
const resetDisplay = () => {
  setBaseFontSize(DEFAULT_CLIENT_FONT_SIZE)
  setDensity(DEFAULT_CLIENT_DENSITY)
  preferences.resetPreferences()
}

export const useDisplaySettings = () => ({
  ...preferences,
  baseFontSize: readonly(baseFontSize),
  density: readonly(density),
  displayVars,
  displayRevision,
  setBaseFontSize,
  setDensity,
  resetDisplay,
})

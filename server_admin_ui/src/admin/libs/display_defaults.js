import { DISPLAY_DEFAULTS } from '@/shared/libs/display_preferences.js'

export const ADMIN_LAYOUT_DEFAULTS = Object.freeze({
  baseFontSize: 14,
  size: 'default',
  colorMode: 'light',
})

export const ADMIN_DISPLAY_DEFAULTS = Object.freeze({
  ...DISPLAY_DEFAULTS,
  fontFamily: 'inter',
  fontWeight: '500',
  tableStyle: 'striped',
})

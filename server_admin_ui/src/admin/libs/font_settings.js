import { ADMIN_DISPLAY_DEFAULTS, ADMIN_LAYOUT_DEFAULTS } from '@/admin/libs/display_defaults.js'
import { DISPLAY_FONT_FAMILIES } from '@/shared/libs/display_preferences.js'

export const ADMIN_FONT_FAMILY_OPTIONS = Object.freeze([
  {
    label: '跟随主题 (中英圆润)',
    value: 'theme',
    stack: '',
  },
  {
    label: 'Inter + 系统',
    value: 'inter',
    stack: "'Inter', -apple-system, BlinkMacSystemFont, 'Segoe UI', Helvetica, Arial, sans-serif",
  },
  {
    label: '系统默认',
    value: 'system',
    stack: "-apple-system, BlinkMacSystemFont, 'Segoe UI', 'PingFang SC', 'Microsoft YaHei UI', 'Microsoft YaHei', sans-serif",
  },
  {
    label: '中文优先',
    value: 'cjk',
    stack: "'Microsoft YaHei UI', 'Microsoft YaHei', 'PingFang SC', 'Noto Sans SC', system-ui, sans-serif",
  },
  ...[['maple_mono', 'Maple Mono'], ['jetbrains_mono', 'JetBrains Mono'], ['varela_round', 'Varela Round'], ['quicksand', 'Quicksand'], ['rounded', '圆润 · 圆体简 (Nunito)'], ['gensen_rounded', '圆润 · 源泉圆体 (Nunito)']].map(([value, label]) => ({ value, label, stack: DISPLAY_FONT_FAMILIES[value] })),
])

export const DEFAULT_ADMIN_FONT_FAMILY = ADMIN_DISPLAY_DEFAULTS.fontFamily
export const ADMIN_BASE_FONT_SIZES = Object.freeze([12, 14, 15, 16, 17, 18])
export const DEFAULT_ADMIN_BASE_FONT_SIZE = ADMIN_LAYOUT_DEFAULTS.baseFontSize

export const normalizeAdminFontFamily = (value) =>
  ADMIN_FONT_FAMILY_OPTIONS.some((option) => option.value === value) ? value : DEFAULT_ADMIN_FONT_FAMILY

export const normalizeAdminBaseFontSize = (value) => {
  const numericValue = typeof value === 'string' ? Number(value) : value
  return ADMIN_BASE_FONT_SIZES.includes(numericValue) ? numericValue : DEFAULT_ADMIN_BASE_FONT_SIZE
}

export const getAdminFontFamilyStack = (value) => {
  const option = ADMIN_FONT_FAMILY_OPTIONS.find((item) => item.value === normalizeAdminFontFamily(value))
  return option?.stack ?? ''
}

export const applyAdminFontSettings = (fontFamily, baseFontSize) => {
  if (typeof document === 'undefined') return
  const root = document.documentElement
  const stack = getAdminFontFamilyStack(fontFamily)
  if (stack) root.style.setProperty('--t-font-family', stack)
  else root.style.removeProperty('--t-font-family')
  root.style.setProperty('--admin-font-reference', `${normalizeAdminBaseFontSize(baseFontSize)}px`)
}

import { hexToRgb, rgbToHex } from '@/admin/libs/theme.js'
import { beginThemeChange } from '@/shared/libs/theme_transition.js'
import * as tonal from '../../shared/libs/theme_tonal_adjust.js'

// 按 level(0-1) 向目标色混合; 目标为 #ffffff/#000000 时与原亮/暗混色公式完全等价
const mixColor = (color, targetHex, level) => {
  const rgb = hexToRgb(color)
  const target = hexToRgb(targetHex)
  if (!rgb || !target) return color
  return rgbToHex(...rgb.map((channel, index) => Math.floor((target[index] - channel) * level + channel)))
}

// 主题预设 - 护眼冷雾置首作为默认旗舰主题, 其余既有预设全部保留
export const THEME_PRESETS = {
  eye_care: {
    label: '护眼冷雾',
    light: { primary: '#2563eb', success: '#0e8a5d', warning: '#b45309', danger: '#c81e1e', info: '#5d6a7e' },
    dark: { primary: '#3b82f6', success: '#34b872', warning: '#d9a136', danger: '#e26b7f', info: '#889ab5' },
    surface: { light: '#f8fafc', dark: '#1b2232' },
    preview: { sidebar: '#e6eaf1', page: '#edf0f5', accent: '#2563eb' },
  },
  slate: {
    label: 'Slate',
    light: { primary: '#6366f1', success: '#22c55e', warning: '#f59e0b', danger: '#ef4444', info: '#64748b' },
    dark: { primary: '#818cf8', success: '#4ade80', warning: '#fbbf24', danger: '#f87171', info: '#94a3b8' },
    preview: { sidebar: '#1e293b', page: '#f1f5f9', accent: '#6366f1' },
  },
  azure: {
    label: 'Azure',
    light: { primary: '#235ec4', success: '#1a7f4b', warning: '#a66308', danger: '#c63636', info: '#566b82' },
    dark: { primary: '#4a8df2', success: '#2ba669', warning: '#c98a1e', danger: '#df5c5c', info: '#8197af' },
    surface: { light: '#eff4f9', dark: '#172232' },
    preview: { sidebar: '#1b2d43', page: '#dfe7f0', accent: '#235ec4' },
  },
  zinc: {
    label: 'Zinc',
    light: { primary: '#32353e', success: '#1a7f46', warning: '#a4650c', danger: '#c53636', info: '#5b5e6b' },
    dark: { primary: '#828ca0', success: '#2ca868', warning: '#c98e20', danger: '#e05e5e', info: '#8a8f9e' },
    surface: { light: '#f2f2f4', dark: '#1e2026' },
    preview: { sidebar: '#e8e9ed', page: '#e2e3e7', accent: '#32353e' },
  },
  emerald: {
    label: 'Emerald',
    light: { primary: '#167554', success: '#1a7f4b', warning: '#a5650c', danger: '#c53a3a', info: '#566d62' },
    dark: { primary: '#249c71', success: '#2ca868', warning: '#c98c20', danger: '#df5c5c', info: '#7f988c' },
    surface: { light: '#eef4f0', dark: '#17231e' },
    preview: { sidebar: '#192d24', page: '#dde7e1', accent: '#167554' },
  },
  classic: {
    label: 'Classic',
    light: { primary: '#1f64ba', success: '#227c40', warning: '#a5630b', danger: '#c73a3a', info: '#5d6774' },
    dark: { primary: '#4b90ef', success: '#30a65a', warning: '#c98a1e', danger: '#e05d5d', info: '#8690a0' },
    surface: { light: '#f2f4f7', dark: '#1d222b' },
    preview: { sidebar: '#283647', page: '#e1e5ec', accent: '#1f64ba' },
  },
  muted: {
    label: 'Muted',
    light: { primary: '#675e56', success: '#307650', warning: '#9e6514', danger: '#b4423d', info: '#69635d' },
    dark: { primary: '#978c80', success: '#3ca16b', warning: '#c48d2b', danger: '#d86661', info: '#908981' },
    surface: { light: '#f3f0ea', dark: '#221f1d' },
    preview: { sidebar: '#282522', page: '#e5e1db', accent: '#675e56' },
  },
  macos: {
    label: 'macOS',
    light: { primary: '#0b63ce', success: '#1d8042', warning: '#a66208', danger: '#c9342b', info: '#5d636e' },
    dark: { primary: '#4692f5', success: '#2ca95d', warning: '#cf891c', danger: '#e45c53', info: '#888e9c' },
    surface: { light: '#f1f3f7', dark: '#1f2127' },
    preview: { sidebar: '#e6e9ef', page: '#e1e4ea', accent: '#0b63ce' },
  },
  liquid_glass: {
    label: 'Liquid Glass',
    light: { primary: '#0e62c7', success: '#1c8044', warning: '#a66208', danger: '#c8352d', info: '#58677a' },
    dark: { primary: '#4792f5', success: '#2ca95e', warning: '#cf8a1d', danger: '#e55c53', info: '#8598b1' },
    surface: { light: '#eef2f7', dark: '#182332' },
    preview: { sidebar: '#e5ebf3', page: '#dce4ee', accent: '#0e62c7' },
  },
  smartisan: {
    label: 'Smartisan',
    light: { primary: '#C0392B', success: '#27AE60', warning: '#F39C12', danger: '#E74C3C', info: '#95A5A6' },
    dark: { primary: '#E74C3C', success: '#2ECC71', warning: '#F1C40F', danger: '#E74C3C', info: '#95A5A6' },
    preview: { sidebar: '#2C2016', page: '#E8E0D8', accent: '#C0392B' },
  },
}

export const THEME_NAMES = Object.keys(THEME_PRESETS)

const COLOR_NAMES = ['primary', 'success', 'warning', 'danger', 'info']
const baseTokenCache = new Map()

const clearTonalOverrides = (style) => {
  for (const key of tonal.ADMIN_TONAL_TOKEN_KEYS) {
    style.removeProperty(key)
  }
}

const readNativeThemeTokens = (themeName, isDark) => {
  if (typeof window === 'undefined') return null
  const root = document.documentElement
  const transparency = root.getAttribute('data-display-transparency') || 'theme'
  const cacheKey = `${themeName}:${isDark ? 'dark' : 'light'}:${transparency}`
  if (baseTokenCache.has(cacheKey)) return baseTokenCache.get(cacheKey)
  clearTonalOverrides(root.style)
  const computed = window.getComputedStyle(root)
  const tokens = {}
  for (const key of tonal.ADMIN_TONAL_TOKEN_KEYS) {
    const val = computed.getPropertyValue(key).trim()
    if (val) tokens[key] = val
  }
  if (tokens['--t-bg-page'] && tokens['--t-bg-surface']) {
    baseTokenCache.set(cacheKey, tokens)
  }
  return tokens
}

export const clearAdminInlineStyles = () => {
  const el = document.documentElement.style
  for (const name of COLOR_NAMES) {
    el.removeProperty(`--el-color-${name}`)
    for (let i = 1; i <= 9; i++) {
      el.removeProperty(`--el-color-${name}-light-${i}`)
      el.removeProperty(`--el-color-${name}-dark-${i}`)
    }
  }
  clearTonalOverrides(el)
  tonal.applyScreenDimOverlay(tonal.DEFAULT_THEME_BRIGHTNESS)
}

// 为一种语义色生成 EP 完整色阶（基色 + 9 级 light + 9 级 dark）
const applyColorScale = (name, hex, isDark, mixBase) => {
  const el = document.documentElement.style
  const lightTarget = mixBase || (isDark ? '#000000' : '#ffffff')
  el.setProperty(`--el-color-${name}`, hex)
  for (let i = 1; i <= 9; i++) {
    el.setProperty(`--el-color-${name}-light-${i}`, mixColor(hex, lightTarget, i / 10))
  }
  for (let i = 1; i <= 9; i++) {
    el.setProperty(`--el-color-${name}-dark-${i}`, mixColor(hex, '#000000', i / 10))
  }
}

// 应用主题(含护眼亮度 35%~115% 与层次对比 80%~135% 连续滑块)
export const applyTheme = (themeName, isDark, options = {}) => {
  const resolvedName = THEME_PRESETS[themeName] ? themeName : 'eye_care'
  const preset = THEME_PRESETS[resolvedName]
  if (!preset || typeof document === 'undefined') return

  const root = document.documentElement
  const dark = Boolean(isDark)
  const brightness = tonal.normalizeThemeBrightness(options.brightness ?? tonal.DEFAULT_THEME_BRIGHTNESS)
  const contrastLevel = tonal.normalizeThemeContrast(options.contrastLevel ?? tonal.DEFAULT_THEME_CONTRAST)
  const contrastEnhanced = Boolean(options.contrastEnhanced)

  beginThemeChange()

  // 1. 同步 dark class 与 data-theme 属性（slate 是默认基础样式表，不需要属性）
  root.classList.toggle('dark', dark)
  if (resolvedName === 'slate') {
    root.removeAttribute('data-theme')
  } else {
    root.setAttribute('data-theme', resolvedName)
  }

  // 2. 整屏压暗调光层(<100% 统一压低整屏整体亮度, 不受增强对比度限制)
  tonal.applyScreenDimOverlay(brightness)

  // 3. >100% 提亮与层次对比度色阶偏移(无障碍增强对比度启用或均为默认时释放行内变量, 零冗余)
  let shiftedSurfaceHex = null
  if (contrastEnhanced || (brightness <= tonal.DEFAULT_THEME_BRIGHTNESS && contrastLevel === tonal.DEFAULT_THEME_CONTRAST)) {
    clearTonalOverrides(root.style)
  } else {
    const baseTokens = readNativeThemeTokens(resolvedName, dark)
    const shifted = tonal.applyTonalAdjustToAdminTokens(baseTokens, dark, brightness, contrastLevel)
    for (const [key, value] of Object.entries(shifted)) {
      root.style.setProperty(key, value)
    }
    if (shifted['--t-bg-surface']) {
      shiftedSurfaceHex = tonal.rgbStringToHex(shifted['--t-bg-surface'])
    }
  }

  // 4. 获取当前明暗模式的色值与混色基底
  const colors = dark ? preset.dark : preset.light
  const mixBase = shiftedSurfaceHex || (preset.surface ? (dark ? preset.surface.dark : preset.surface.light) : null)

  // 5. 设置各语义色完整色阶
  applyColorScale('primary', colors.primary, dark, mixBase)
  applyColorScale('success', colors.success, dark, mixBase)
  applyColorScale('warning', colors.warning, dark, mixBase)
  applyColorScale('danger', colors.danger, dark, mixBase)
  applyColorScale('info', colors.info, dark, mixBase)
}

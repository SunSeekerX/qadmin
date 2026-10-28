import { handleThemeStyle, getLightColor, getDarkColor } from '@/admin/libs/theme.js'
import { beginThemeChange } from '@/shared/libs/theme_transition.js'

// 主题预设 - 每套主题的品牌色
export const THEME_PRESETS = {
  slate: {
    label: 'Slate',
    light: { primary: '#6366f1', success: '#22c55e', warning: '#f59e0b', danger: '#ef4444', info: '#64748b' },
    dark: { primary: '#818cf8', success: '#4ade80', warning: '#fbbf24', danger: '#f87171', info: '#94a3b8' },
    preview: { sidebar: '#1e293b', page: '#f1f5f9', accent: '#6366f1' },
  },
  azure: {
    label: 'Azure',
    light: { primary: '#2563eb', success: '#16a34a', warning: '#d97706', danger: '#dc2626', info: '#64748b' },
    dark: { primary: '#3b82f6', success: '#4ade80', warning: '#fbbf24', danger: '#f87171', info: '#94a3b8' },
    preview: { sidebar: '#1e3a5f', page: '#f0f9ff', accent: '#2563eb' },
  },
  zinc: {
    label: 'Zinc',
    light: { primary: '#18181b', success: '#16a34a', warning: '#ca8a04', danger: '#dc2626', info: '#71717a' },
    dark: { primary: '#71717a', success: '#4ade80', warning: '#facc15', danger: '#f87171', info: '#a1a1aa' },
    preview: { sidebar: '#fafafa', page: '#fafafa', accent: '#18181b' },
  },
  emerald: {
    label: 'Emerald',
    light: { primary: '#059669', success: '#22c55e', warning: '#d97706', danger: '#dc2626', info: '#64748b' },
    dark: { primary: '#34d399', success: '#4ade80', warning: '#fbbf24', danger: '#f87171', info: '#94a3b8' },
    preview: { sidebar: '#14532d', page: '#f0fdf4', accent: '#059669' },
  },
  classic: {
    label: 'Classic',
    light: { primary: '#409EFF', success: '#67C23A', warning: '#E6A23C', danger: '#F56C6C', info: '#909399' },
    dark: { primary: '#409EFF', success: '#67C23A', warning: '#E6A23C', danger: '#F56C6C', info: '#909399' },
    preview: { sidebar: '#304156', page: '#f0f2f5', accent: '#409EFF' },
  },
  muted: {
    label: 'Muted',
    light: { primary: '#78716c', success: '#86efac', warning: '#fcd34d', danger: '#fca5a5', info: '#a8a29e' },
    dark: { primary: '#a8a29e', success: '#4ade80', warning: '#fbbf24', danger: '#f87171', info: '#78716c' },
    preview: { sidebar: '#292524', page: '#fafaf9', accent: '#78716c' },
  },
  macos: {
    label: 'macOS',
    light: { primary: '#007AFF', success: '#34C759', warning: '#FF9500', danger: '#FF3B30', info: '#8E8E93' },
    dark: { primary: '#0A84FF', success: '#30D158', warning: '#FF9F0A', danger: '#FF453A', info: '#98989D' },
    preview: { sidebar: '#f2f2f2', page: '#F5F5F7', accent: '#007AFF' },
  },
  liquid_glass: {
    label: 'Liquid Glass',
    light: { primary: '#007AFF', success: '#34C759', warning: '#FF9500', danger: '#FF3B30', info: '#8E8E93' },
    dark: { primary: '#0A84FF', success: '#30D158', warning: '#FF9F0A', danger: '#FF453A', info: '#98989D' },
    preview: { sidebar: 'rgba(232,241,255,0.7)', page: '#EEF6FF', accent: '#5AC8FA' },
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

export const clearAdminInlineStyles = () => {
  const el = document.documentElement.style
  for (const name of COLOR_NAMES) {
    el.removeProperty(`--el-color-${name}`)
    for (let i = 1; i <= 9; i++) {
      el.removeProperty(`--el-color-${name}-light-${i}`)
      el.removeProperty(`--el-color-${name}-dark-${i}`)
    }
  }
}

// 为一种语义色生成 EP 完整色阶（基色 + 9 级 light + 9 级 dark）
const applyColorScale = (name, hex, isDark) => {
  const el = document.documentElement.style
  el.setProperty(`--el-color-${name}`, hex)
  for (let i = 1; i <= 9; i++) {
    const lightVariant = isDark ? getDarkColor(hex, i / 10) : getLightColor(hex, i / 10)
    el.setProperty(`--el-color-${name}-light-${i}`, lightVariant)
  }
  for (let i = 1; i <= 9; i++) {
    el.setProperty(`--el-color-${name}-dark-${i}`, getDarkColor(hex, i / 10))
  }
}

// 应用主题
export const applyTheme = (themeName, isDark) => {
  const preset = THEME_PRESETS[themeName]
  if (!preset) return

  beginThemeChange()

  // 1. 设置 data-theme 属性（slate 是默认值，不需要属性）
  if (themeName === 'slate') {
    document.documentElement.removeAttribute('data-theme')
  } else {
    document.documentElement.setAttribute('data-theme', themeName)
  }

  // 2. 获取当前明暗模式的色值
  const colors = isDark ? preset.dark : preset.light

  // 3. 设置 EP primary 色阶（复用 handleThemeStyle）
  handleThemeStyle(colors.primary, isDark)

  // 4. 设置其他语义色完整色阶
  applyColorScale('success', colors.success, isDark)
  applyColorScale('warning', colors.warning, isDark)
  applyColorScale('danger', colors.danger, isDark)
  applyColorScale('info', colors.info, isDark)
}

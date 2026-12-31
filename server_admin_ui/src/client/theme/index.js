// useTheme composable - 模块级别共享状态
import { ref, computed, watchEffect } from 'vue'

import { setClientThemeVars } from '@/shared/libs/version_check.js'
import { env } from '@/shared/libs/env.js'
import { storage as preferenceStorage, ClientDisplayKeys } from '@/shared/libs/storage/index.js'
import { getDisplayPalette } from '@/shared/libs/display_preferences.js'
import { beginThemeChange } from '@/shared/libs/theme_transition.js'
import { applyScreenDimOverlay } from '@/shared/libs/theme_tonal_adjust.js'
import { applyClientScrollbarTheme } from './apply_scrollbar.js'
import { useDisplaySettings } from './display.js'
import { themes, defaultTheme } from './themes.js'
import * as themeUtils from './utils.js'

// 导入全局 CSS
import './theme.css'
import './theme_fx.css'
import './controls.css'
import './filter_highlight.css'

// 安全的 localStorage 访问（兼容 SSR/测试环境）
const storage = typeof window !== 'undefined' && window.localStorage ? window.localStorage : null
const getStorage = (key, fallback) => storage?.getItem(key) ?? fallback
const setStorage = (key, value) => storage?.setItem(key, value)

// 模块级别的响应式状态（所有组件共享）
const currentTheme = ref(getStorage('keyQueryTheme', defaultTheme))
const display = useDisplaySettings()
const storedMode = preferenceStorage.get(ClientDisplayKeys.colorMode, getStorage('keyQueryDark', 'false') === 'true' ? 'dark' : 'light')
const colorMode = ref(['auto', 'light', 'dark'].includes(storedMode) ? storedMode : 'light')
const isDark = computed(() => (colorMode.value === 'auto' ? display.systemDark.value : colorMode.value === 'dark'))

// 布局模式
const layoutMode = ref(getStorage('keyQueryLayout', 'dashboard'))
if (layoutMode.value !== 'dashboard' && layoutMode.value !== 'compact') {
  layoutMode.value = 'dashboard'
  setStorage('keyQueryLayout', 'dashboard')
}

// 验证主题
const hasTheme = (key) => Object.prototype.hasOwnProperty.call(themes, key)
if (!hasTheme(currentTheme.value)) {
  currentTheme.value = defaultTheme
  setStorage('keyQueryTheme', defaultTheme)
}

// 当前主题配置(按护眼亮度 + 层次对比度滑块动态偏移表面色板)
const baseTheme = computed(() => {
  const t = hasTheme(currentTheme.value) ? themes[currentTheme.value] : themes[defaultTheme]
  const raw = isDark.value ? t.dark : t.light
  const lit = themeUtils.applyBrightnessToTheme(raw, isDark.value, display.brightness.value)
  return themeUtils.applyContrastToTheme(lit, isDark.value, display.contrastLevel.value)
})
const theme = computed(() => {
  const base = baseTheme.value
  const palette = getDisplayPalette(
    display.contrastEnhanced.value ? isDark.value : isDark.value || themeUtils.getLuminance(base.textPrimary) >= 128,
  )
  if (display.contrastEnhanced.value) {
    return {
      ...base,
      primary: palette.accent,
      secondary: palette.secondary,
      accent: palette.accent,
      textPrimary: palette.primary,
      textSecondary: palette.secondary,
      glassBg: palette.surface,
      glassBorder: palette.border,
      gradientStart: palette.page,
      gradientMid: palette.page,
      gradientEnd: palette.page,
      tabActiveBg: palette.selected,
      tabActiveColor: palette.primary,
      noBlur: true,
    }
  }
  if (display.transparency.value === 'theme') return base
  if (currentTheme.value === 'eye_care') return base
  return {
    ...base,
    glassBg: display.transparency.value === 'solid' ? palette.surface : themeUtils.clampAlpha(base.glassBg, 0.96),
  }
})

// 是否浅色背景（通过文字颜色亮度判断，支持 hex/rgb/rgba）
const isLightBg = computed(() => {
  const t = theme.value
  return !isDark.value && themeUtils.getLuminance(t.textPrimary) < 128
})

// 完整主题配置（含 morphology）
const themeConfig = computed(() => (hasTheme(currentTheme.value) ? themes[currentTheme.value] : themes[defaultTheme]))

// CSS 变量
const cssVars = computed(() => {
  const vars = themeUtils.computeCssVars(
    theme.value,
    isDark.value,
    isLightBg.value,
    themeConfig.value.morphology,
    currentTheme.value,
  )
  if (display.transparency.value !== 'theme') {
    vars['--glass-bg-dialog'] = theme.value.glassBg
    vars['--liquid-dialog-tint-bg'] = theme.value.glassBg
  } else vars['--liquid-dialog-tint-bg'] = vars['--glass-bg-dialog']
  if (display.contrastEnhanced.value) {
    const palette = getDisplayPalette(isDark.value)
    Object.assign(vars, {
      '--text-muted': palette.muted,
      '--btn-bg': palette.subtle,
      '--btn-bg-hover': palette.hover,
      '--btn-bg-active': palette.selected,
      '--btn-active-color': palette.primary,
      '--btn-primary-color': palette.accentText,
      '--input-bg': palette.surface,
      '--input-bg-focus': palette.subtle,
      '--input-border-focus': palette.accent,
      '--code-bg': palette.subtle,
      '--border-color': palette.border,
      '--card-item-bg': palette.subtle,
      '--stat-green': palette.green,
      '--stat-red': palette.red,
      '--stat-yellow': palette.amber,
      '--stat-orange': palette.amber,
      '--stat-blue': palette.blue,
      '--stat-total': palette.blue,
      '--stat-purple': palette.purple,
      '--stat-pink': palette.pink,
      '--stat-cyan': palette.cyan,
      '--stat-teal': palette.teal,
      '--stat-emerald': palette.green,
      '--stat-gray': palette.muted,
      '--status-green-bg': palette.subtle,
      '--status-red-bg': palette.subtle,
      '--status-amber-bg': palette.subtle,
      '--status-blue-bg': palette.subtle,
      '--status-gray-bg': palette.subtle,
    })
  }
  return { ...vars, ...display.displayVars.value }
})

// 弹窗背景
const dialogBg = computed(() => cssVars.value['--glass-bg-dialog'])

// 把当前客户端主题 CSS 变量发布给版本提示（body 级浮层），shared 层据此套主题而不反向依赖 biz
setClientThemeVars(() => cssVars.value)

// 在 <html> 上设置 data-client-theme 属性，供 theme_fx.css 选择器使用
watchEffect(() => {
  if (typeof document === 'undefined') return
  beginThemeChange()
  document.documentElement.setAttribute('data-client-theme', currentTheme.value)
  document.documentElement.classList.toggle('data-client-dark', isDark.value)
  document.documentElement.setAttribute('data-client-density', display.density.value)
  applyScreenDimOverlay(display.contrastEnhanced.value ? Math.min(display.brightness.value, 100) : display.brightness.value)
  applyClientScrollbarTheme(theme.value, isDark.value, display.contrastEnhanced.value ? '' : currentTheme.value)
  for (const [name, value] of Object.entries(cssVars.value)) document.documentElement.style.setProperty(name, value)
})

// 背景渐变样式（neonHK 图片由 BgLayer 组件处理）
const bgStyle = computed(() => {
  if (display.contrastEnhanced.value) return { background: getDisplayPalette(isDark.value).page }
  if (currentTheme.value === 'neonHK') {
    return { background: 'transparent' }
  }
  const t = theme.value
  if (currentTheme.value === 'eye_care') {
    const base = `linear-gradient(145deg, ${t.gradientStart} 0%, ${t.gradientEnd} 100%)`
    if (isDark.value) {
      return {
        background: [
          'radial-gradient(ellipse 64% 56% at 12% 8%, rgba(96, 165, 250, 0.075) 0%, transparent 62%)',
          'radial-gradient(ellipse 58% 52% at 88% 86%, rgba(99, 102, 241, 0.055) 0%, transparent 60%)',
          base,
        ].join(', '),
      }
    }
    return {
      background: [
        'radial-gradient(ellipse 64% 56% at 12% 8%, rgba(59, 130, 246, 0.05) 0%, transparent 62%)',
        'radial-gradient(ellipse 58% 52% at 88% 86%, rgba(14, 165, 233, 0.04) 0%, transparent 60%)',
        base,
      ].join(', '),
    }
  }
  if (currentTheme.value === 'liquid_glass') {
    const base = t.gradientMid
      ? `linear-gradient(135deg, ${t.gradientStart} 0%, ${t.gradientMid} 50%, ${t.gradientEnd} 100%)`
      : `linear-gradient(135deg, ${t.gradientStart} 0%, ${t.gradientEnd} 100%)`
    if (isDark.value) {
      return {
        background: [
          'radial-gradient(ellipse 90% 70% at 15% 20%, rgba(50, 65, 85, 0.55) 0%, transparent 58%)',
          'radial-gradient(ellipse 80% 60% at 85% 15%, rgba(40, 55, 75, 0.45) 0%, transparent 52%)',
          'radial-gradient(ellipse 70% 80% at 65% 85%, rgba(35, 50, 70, 0.4) 0%, transparent 55%)',
          base,
        ].join(', '),
      }
    }
    return {
      background: [
        'radial-gradient(ellipse 90% 70% at 15% 20%, rgba(180, 200, 220, 0.55) 0%, transparent 58%)',
        'radial-gradient(ellipse 80% 60% at 85% 15%, rgba(200, 210, 225, 0.45) 0%, transparent 52%)',
        'radial-gradient(ellipse 70% 80% at 65% 85%, rgba(170, 190, 210, 0.4) 0%, transparent 55%)',
        base,
      ].join(', '),
    }
  }
  const gradient = t.gradientMid
    ? `linear-gradient(135deg, ${t.gradientStart} 0%, ${t.gradientMid} 50%, ${t.gradientEnd} 100%)`
    : `linear-gradient(135deg, ${t.gradientStart} 0%, ${t.gradientEnd} 100%)`
  const overlay = t.bgOverlay
  return {
    background: overlay ? `${overlay}, ${gradient}` : gradient,
  }
})

// 切换主题
const setTheme = (key) => {
  if (hasTheme(key)) {
    currentTheme.value = key
    setStorage('keyQueryTheme', key)
  }
}

// 切换暗色模式（支持传入布尔值或切换）
const toggleDark = (val) => {
  setColorMode((typeof val === 'boolean' ? val : !isDark.value) ? 'dark' : 'light')
}
const setColorMode = (value) => {
  if (!['auto', 'light', 'dark'].includes(value)) return
  colorMode.value = value
  preferenceStorage.set(ClientDisplayKeys.colorMode, value)
  setStorage('keyQueryDark', isDark.value)
}

// 切换布局模式
const setLayoutMode = (mode) => {
  if (mode === 'dashboard' || mode === 'compact') {
    layoutMode.value = mode
    setStorage('keyQueryLayout', mode)
  }
}

// Logo 图标：有 VITE_SITE_BADGE 时用对应 logo（如 client-logo-hk），否则用默认
const siteBadge = env.siteBadge
const logoIcon = siteBadge ? `client-logo-${siteBadge.toLowerCase()}` : 'client-logo'

// composable 函数
export const useTheme = () => ({
  colorMode,
  setColorMode,
  brightness: display.brightness,
  setBrightness: display.setBrightness,
  contrastLevel: display.contrastLevel,
  setContrastLevel: display.setContrastLevel,
  themes,
  currentTheme,
  isDark,
  theme,
  isLightBg,
  cssVars,
  dialogBg,
  bgStyle,
  logoIcon,
  setTheme,
  toggleDark,
  layoutMode,
  setLayoutMode,
  getTagTextColor: themeUtils.getTagTextColor,
  getLuminance: themeUtils.getLuminance,
})

// 导出工具函数供直接使用
export { getLuminance, getTagTextColor } from './utils.js'
export { themes, defaultTheme } from './themes.js'

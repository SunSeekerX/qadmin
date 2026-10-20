// useTheme composable - 模块级别共享状态
import { ref, computed, watchEffect } from 'vue'

import { setClientThemeVars } from '@/shared/libs/version_check.js'
import { env } from '@/shared/libs/env.js'
import { storage as preferenceStorage, ClientDisplayKeys } from '@/shared/libs/storage/index.js'
import { getDisplayPalette } from '@/shared/libs/display_preferences.js'
import { useDisplaySettings } from './display.js'
import { themes, defaultTheme } from './themes.js'
import { getLuminance, getTagTextColor, clampAlpha, computeCssVars } from './utils.js'

// 导入全局 CSS
import './theme.css'
import './theme_fx.css'

// 安全的 localStorage 访问（兼容 SSR/测试环境）
const storage = typeof window !== 'undefined' && window.localStorage ? window.localStorage : null
const getStorage = (key, fallback) => storage?.getItem(key) ?? fallback
const setStorage = (key, value) => storage?.setItem(key, value)

// 模块级别的响应式状态（所有组件共享）
const currentTheme = ref(getStorage('keyQueryTheme', defaultTheme))
const display = useDisplaySettings()
const storedMode = preferenceStorage.get(ClientDisplayKeys.colorMode, getStorage('keyQueryDark', 'false') === 'true' ? 'dark' : 'light')
const colorMode = ref(['auto', 'light', 'dark'].includes(storedMode) ? storedMode : 'light')
const isDark = computed(() => colorMode.value === 'auto' ? display.systemDark.value : colorMode.value === 'dark')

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

// 当前主题配置
const baseTheme = computed(() => {
  const t = hasTheme(currentTheme.value) ? themes[currentTheme.value] : themes[defaultTheme]
  return isDark.value ? t.dark : t.light
})
const theme = computed(() => {
  const base = baseTheme.value
  const palette = getDisplayPalette(display.contrastEnhanced.value ? isDark.value : isDark.value || getLuminance(base.textPrimary) >= 128)
  if (display.contrastEnhanced.value) return {
    ...base, primary: palette.accent, secondary: palette.secondary, accent: palette.accent,
    textPrimary: palette.primary, textSecondary: palette.secondary, glassBg: palette.surface,
    glassBorder: palette.border, gradientStart: palette.page, gradientMid: palette.page,
    gradientEnd: palette.page, tabActiveBg: palette.selected, tabActiveColor: palette.primary, noBlur: true,
  }
  if (display.transparency.value === 'theme') return base
  return { ...base, glassBg: display.transparency.value === 'solid' ? palette.surface : clampAlpha(base.glassBg, 0.96) }
})

// 是否浅色背景（通过文字颜色亮度判断，支持 hex/rgb/rgba）
const isLightBg = computed(() => {
  const t = theme.value
  return !isDark.value && getLuminance(t.textPrimary) < 128
})

// 完整主题配置（含 morphology）
const themeConfig = computed(() => hasTheme(currentTheme.value) ? themes[currentTheme.value] : themes[defaultTheme])

// CSS 变量
const cssVars = computed(() => {
  const vars = { ...computeCssVars(theme.value, isDark.value, isLightBg.value, themeConfig.value.morphology), ...display.displayVars.value }
  if (display.transparency.value !== 'theme') vars['--glass-bg-dialog'] = theme.value.glassBg
  if (display.contrastEnhanced.value) {
    const palette = getDisplayPalette(isDark.value)
    Object.assign(vars, { '--text-muted': palette.muted, '--btn-bg': palette.subtle, '--btn-bg-hover': palette.hover, '--btn-bg-active': palette.selected, '--btn-active-color': palette.primary, '--code-bg': palette.subtle, '--input-bg': palette.surface, '--border-color': palette.border })
  }
  return vars
})

// 弹窗背景：glassBg 的高不透明度版本，供 inline-style dialog 使用（glass-card dialog 通过 CSS 变量覆盖）
const dialogBg = computed(() => clampAlpha(theme.value.glassBg, 0.82))

// 把当前客户端主题 CSS 变量发布给版本提示（body 级浮层），shared 层据此套主题而不反向依赖 biz
setClientThemeVars(() => cssVars.value)

// 在 <html> 上设置 data-client-theme 属性，供 theme_fx.css 选择器使用
watchEffect(() => {
  if (typeof document === 'undefined') return
  document.documentElement.setAttribute('data-client-theme', currentTheme.value)
  document.documentElement.classList.toggle('data-client-dark', isDark.value)
  for (const [name, value] of Object.entries(cssVars.value)) document.documentElement.style.setProperty(name, value)
})

// 背景渐变样式（neonHK 图片由 BgLayer 组件处理）
const bgStyle = computed(() => {
  if (currentTheme.value === 'neonHK') {
    // 透明，让 BgLayer 的 fixed 图片层透出来
    return { background: 'transparent' }
  }
  const t = theme.value
  const gradient = t.gradientMid
    ? `linear-gradient(135deg, ${t.gradientStart} 0%, ${t.gradientMid} 50%, ${t.gradientEnd} 100%)`
    : `linear-gradient(135deg, ${t.gradientStart} 0%, ${t.gradientEnd} 100%)`
  const overlay = t.bgOverlay
  // 静态渐变: 不再持续流动。流动动画会让全屏背景每帧重绘, 逼着页面上所有 backdrop-filter 毛玻璃层每帧重做模糊采样,
  // 静止页面也持续 ~20% GPU 空转(实测每秒 269 次 Paint)。装饰性动效不值这个常驻开销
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
  getTagTextColor,
  getLuminance,
})

// 导出工具函数供直接使用
export { getLuminance, getTagTextColor } from './utils.js'
export { themes, defaultTheme } from './themes.js'

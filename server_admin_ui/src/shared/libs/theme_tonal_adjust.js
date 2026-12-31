// 纯色板亮度与层次对比调节引擎(L0 共享层: client 与 admin 共用)
// 亮度 < 100% 通过整屏压暗调光层统一压低整体亮度(卡片/按钮/标签/图表/弹窗同比例降亮, 不双重压暗);
// 亮度 > 100% 与层次对比度(80%~135%)仅偏移表面/侧栏/输入框/表格/文字色板, 不靠加粗边框充当对比度.

export const THEME_BRIGHTNESS_MIN = 35
export const THEME_BRIGHTNESS_MAX = 115
export const DEFAULT_THEME_BRIGHTNESS = 100
export const THEME_BRIGHTNESS_PRESETS = Object.freeze([50, 75, 100, 110])

export const THEME_CONTRAST_MIN = 80
export const THEME_CONTRAST_MAX = 135
export const DEFAULT_THEME_CONTRAST = 100
export const THEME_CONTRAST_PRESETS = Object.freeze([90, 100, 115, 130])

export const normalizeThemeBrightness = (value) => {
  if (value === null || value === undefined || value === '') return DEFAULT_THEME_BRIGHTNESS
  const num = Number(value)
  if (!Number.isFinite(num)) return DEFAULT_THEME_BRIGHTNESS
  return Math.round(Math.min(THEME_BRIGHTNESS_MAX, Math.max(THEME_BRIGHTNESS_MIN, num)))
}

export const normalizeThemeContrast = (value) => {
  if (value === null || value === undefined || value === '') return DEFAULT_THEME_CONTRAST
  const num = Number(value)
  if (!Number.isFinite(num)) return DEFAULT_THEME_CONTRAST
  return Math.round(Math.min(THEME_CONTRAST_MAX, Math.max(THEME_CONTRAST_MIN, num)))
}

// 整屏压暗调光层透明度: 100%..115% 返回 0(零额外合成层), 99%..35% 线性映射为 0.01..0.65(等价于显示器背光 RGB * pct/100)
export const computeScreenDimAlpha = (brightness = DEFAULT_THEME_BRIGHTNESS) => {
  const pct = normalizeThemeBrightness(brightness)
  if (pct >= 100) return 0
  return Number(Math.min(0.68, Math.max(0, (100 - pct) / 100)).toFixed(3))
}

export const applyScreenDimOverlay = (brightness = DEFAULT_THEME_BRIGHTNESS) => {
  if (typeof document === 'undefined') return 0
  const root = document.documentElement
  const alpha = computeScreenDimAlpha(brightness)
  if (alpha > 0) {
    root.setAttribute('data-screen-dim', '1')
    root.style.setProperty('--theme-screen-dim', String(alpha))
  } else {
    root.removeAttribute('data-screen-dim')
    root.style.removeProperty('--theme-screen-dim')
  }
  return alpha
}

// 解析颜色为 [r, g, b, a], 支持 hex(#rgb/#rrggbb), rgb(), rgba(); 非法值返回 null
export const parseColorWithAlpha = (color) => {
  if (!color || typeof color !== 'string') return null
  const trimmed = color.trim()
  if (trimmed.startsWith('#')) {
    const fullHex = /^#?([a-f\d]{2})([a-f\d]{2})([a-f\d]{2})$/i.exec(trimmed)
    if (fullHex) return [parseInt(fullHex[1], 16), parseInt(fullHex[2], 16), parseInt(fullHex[3], 16), 1]
    const shortHex = /^#?([a-f\d])([a-f\d])([a-f\d])$/i.exec(trimmed)
    if (shortHex) {
      return [
        parseInt(shortHex[1] + shortHex[1], 16),
        parseInt(shortHex[2] + shortHex[2], 16),
        parseInt(shortHex[3] + shortHex[3], 16),
        1,
      ]
    }
    return null
  }
  const rgbMatch = trimmed.match(/^rgba?\s*\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)(?:\s*,\s*([\d.]+))?\s*\)$/i)
  if (rgbMatch) {
    const a = rgbMatch[4] !== undefined ? Math.min(1, Math.max(0, Number(rgbMatch[4]))) : 1
    return [Number(rgbMatch[1]), Number(rgbMatch[2]), Number(rgbMatch[3]), a]
  }
  return null
}

export const parseColor = (color) => {
  const parsed = parseColorWithAlpha(color)
  return parsed ? [parsed[0], parsed[1], parsed[2]] : [128, 128, 128]
}

export const getLuminance = (color) => {
  const rgb = parseColor(color)
  return (rgb[0] * 299 + rgb[1] * 587 + rgb[2] * 114) / 1000
}

export const mixRgbChannels = (from, to, t) => {
  const ratio = Math.min(0.92, Math.max(0, t))
  return [
    Math.round(from[0] + (to[0] - from[0]) * ratio),
    Math.round(from[1] + (to[1] - from[1]) * ratio),
    Math.round(from[2] + (to[2] - from[2]) * ratio),
  ]
}

export const shiftColor = (color, targetRgb, t) => {
  if (!color || t <= 0) return color
  const parsed = parseColorWithAlpha(color)
  if (!parsed || parsed[3] <= 0) return color
  const [r, g, b] = mixRgbChannels(parsed, targetRgb, t)
  const a = parsed[3]
  return a >= 0.999 ? `rgb(${r}, ${g}, ${b})` : `rgba(${r}, ${g}, ${b}, ${Number(a.toFixed(3))})`
}

export const rgbStringToHex = (color) => {
  const parsed = parseColorWithAlpha(color)
  if (!parsed) return null
  return `#${parsed
    .slice(0, 3)
    .map((ch) => Math.min(255, Math.max(0, Math.round(ch))).toString(16).padStart(2, '0'))
    .join('')}`
}

export const scaleColorAlpha = (color, factor, maxAlpha = 0.28) => {
  if (!color || factor === 1) return color
  const parsed = parseColorWithAlpha(color)
  if (!parsed || parsed[3] <= 0 || parsed[3] >= 0.999) return color
  const nextAlpha = Math.min(maxAlpha, Math.max(0.02, parsed[3] * factor))
  return `rgba(${parsed[0]}, ${parsed[1]}, ${parsed[2]}, ${Number(nextAlpha.toFixed(3))})`
}

// 客户端色板亮度调节(>100% 轻柔提亮表面; <100% 由整屏压暗调光层统一压低整体亮度, 避免背景与按钮/图表失衡或双重压暗)
export const applyBrightnessToPalette = (base, isDark, brightness = DEFAULT_THEME_BRIGHTNESS) => {
  const pct = normalizeThemeBrightness(brightness)
  if (!base || pct <= 100) return base
  const delta = (pct - 100) / 100
  if (delta <= 0) return base

  const darkSurface = isDark || getLuminance(base.textPrimary) >= 128
  const textRgb = parseColor(base.textPrimary)
  const out = { ...base }
  const shiftKey = (key, target, ratio) => {
    if (out[key]) out[key] = shiftColor(out[key], target, ratio)
  }

  if (!darkSurface) {
    const white = [255, 255, 255]
    const surfT = Math.min(0.68, delta * 2.2)
    const borderT = delta * 0.5
    shiftKey('gradientStart', white, surfT)
    shiftKey('gradientMid', white, surfT)
    shiftKey('gradientEnd', white, surfT)
    shiftKey('sidebarBg', white, surfT * 0.9)
    shiftKey('topbarBg', white, surfT)
    shiftKey('glassBg', white, Math.min(0.85, surfT * 1.12))
    shiftKey('cardHover', white, Math.min(0.9, surfT * 1.18))
    shiftKey('cardSelected', white, surfT * 0.82)
    shiftKey('surfaceSub', white, surfT * 0.86)
    shiftKey('inputBg', white, surfT * 0.82)
    shiftKey('inputBgFocus', white, surfT * 1.05)
    shiftKey('codeBg', white, surfT * 0.82)
    shiftKey('codeBgHover', white, surfT * 0.82)
    shiftKey('glassBorder', white, borderT)
    shiftKey('borderStrong', white, borderT * 0.85)
    shiftKey('scrollbarTrack', white, surfT)
    return out
  }

  const liftTarget = mixRgbChannels([190, 200, 215], textRgb, 0.3)
  const surfT = Math.min(0.32, delta * 0.95)
  const borderT = Math.min(0.36, delta * 0.85)
  shiftKey('gradientStart', liftTarget, surfT)
  shiftKey('gradientMid', liftTarget, surfT)
  shiftKey('gradientEnd', liftTarget, surfT)
  shiftKey('sidebarBg', liftTarget, surfT * 0.9)
  shiftKey('topbarBg', liftTarget, surfT)
  shiftKey('glassBg', liftTarget, surfT * 1.1)
  shiftKey('cardHover', liftTarget, surfT * 1.15)
  shiftKey('cardSelected', liftTarget, surfT * 0.95)
  shiftKey('surfaceSub', liftTarget, surfT * 1.06)
  shiftKey('inputBg', liftTarget, surfT * 0.94)
  shiftKey('inputBgFocus', liftTarget, surfT * 1.05)
  shiftKey('codeBg', liftTarget, surfT * 0.94)
  shiftKey('codeBgHover', liftTarget, surfT * 1.02)
  shiftKey('glassBorder', liftTarget, borderT)
  shiftKey('borderStrong', liftTarget, borderT * 0.9)
  shiftKey('scrollbarTrack', liftTarget, surfT)
  return out
}

// 客户端色板层次对比度调节(80%~135%)
export const applyContrastToPalette = (base, isDark, contrastLevel = DEFAULT_THEME_CONTRAST) => {
  const pct = Number(contrastLevel)
  if (!base || !Number.isFinite(pct) || pct === 100) return base
  const clamped = Math.min(THEME_CONTRAST_MAX, Math.max(THEME_CONTRAST_MIN, pct))
  const delta = (clamped - 100) / 100
  if (delta === 0) return base

  const darkSurface = isDark || getLuminance(base.textPrimary) >= 128
  const out = { ...base }
  const shiftKey = (key, target, ratio) => {
    if (out[key]) out[key] = shiftColor(out[key], target, ratio)
  }

  if (!darkSurface) {
    if (delta > 0) {
      const norm = delta / 0.35
      const canvasCool = [184, 196, 216]
      const pureLift = [255, 255, 255]
      shiftKey('gradientStart', canvasCool, norm * 0.44)
      shiftKey('gradientMid', canvasCool, norm * 0.46)
      shiftKey('gradientEnd', canvasCool, norm * 0.48)
      shiftKey('sidebarBg', [176, 189, 210], norm * 0.52)
      shiftKey('topbarBg', canvasCool, norm * 0.44)
      shiftKey('surfaceSub', [178, 191, 212], norm * 0.48)
      shiftKey('inputBg', [176, 189, 210], norm * 0.5)
      shiftKey('codeBg', [180, 193, 214], norm * 0.46)
      shiftKey('codeBgHover', [170, 184, 206], norm * 0.46)
      shiftKey('glassBg', pureLift, norm * 0.72)
      shiftKey('cardHover', pureLift, norm * 0.8)
      shiftKey('inputBgFocus', pureLift, norm * 0.7)
      shiftKey('textPrimary', [10, 16, 30], norm * 0.48)
      shiftKey('textSecondary', [22, 32, 50], norm * 0.52)
      shiftKey('textMuted', [52, 66, 88], norm * 0.58)
      shiftKey('tabActiveColor', [20, 56, 168], norm * 0.25)
      if (out.glassBorder) out.glassBorder = scaleColorAlpha(out.glassBorder, 1 + norm * 0.35, 0.22)
      if (out.borderStrong) out.borderStrong = scaleColorAlpha(out.borderStrong, 1 + norm * 0.35, 0.3)
    } else {
      const norm = -delta / 0.2
      shiftKey('textPrimary', [78, 90, 110], norm * 0.22)
      shiftKey('textSecondary', [104, 116, 136], norm * 0.16)
      shiftKey('glassBg', parseColor(out.gradientMid || out.gradientStart), norm * 0.36)
      shiftKey('sidebarBg', parseColor(out.gradientStart), norm * 0.32)
      if (out.glassBorder) out.glassBorder = scaleColorAlpha(out.glassBorder, 1 - norm * 0.3, 0.2)
    }
    return out
  }

  if (delta > 0) {
    const norm = delta / 0.35
    const deepCanvas = [6, 9, 16]
    const slateLift = [46, 58, 84]
    shiftKey('gradientStart', deepCanvas, norm * 0.54)
    shiftKey('gradientMid', deepCanvas, norm * 0.56)
    shiftKey('gradientEnd', deepCanvas, norm * 0.58)
    shiftKey('sidebarBg', [4, 7, 13], norm * 0.58)
    shiftKey('topbarBg', deepCanvas, norm * 0.54)
    shiftKey('inputBg', [4, 7, 13], norm * 0.52)
    shiftKey('codeBg', [6, 9, 16], norm * 0.5)
    shiftKey('glassBg', slateLift, norm * 0.42)
    shiftKey('cardHover', [56, 70, 100], norm * 0.42)
    shiftKey('cardSelected', [44, 72, 118], norm * 0.36)
    shiftKey('surfaceSub', [52, 66, 94], norm * 0.4)
    shiftKey('inputBgFocus', slateLift, norm * 0.38)
    shiftKey('codeBgHover', [40, 52, 76], norm * 0.36)
    shiftKey('textPrimary', [252, 253, 255], norm * 0.58)
    shiftKey('textSecondary', [224, 234, 248], norm * 0.52)
    shiftKey('textMuted', [182, 198, 222], norm * 0.56)
    shiftKey('tabActiveColor', [147, 197, 253], norm * 0.32)
    if (out.glassBorder) out.glassBorder = scaleColorAlpha(out.glassBorder, 1 + norm * 0.35, 0.24)
    if (out.borderStrong) out.borderStrong = scaleColorAlpha(out.borderStrong, 1 + norm * 0.35, 0.32)
  } else {
    const norm = -delta / 0.2
    shiftKey('textPrimary', [168, 182, 204], norm * 0.26)
    shiftKey('textSecondary', [142, 156, 178], norm * 0.18)
    shiftKey('glassBg', parseColor(out.gradientMid || out.gradientStart), norm * 0.34)
    shiftKey('sidebarBg', parseColor(out.gradientStart), norm * 0.32)
    if (out.glassBorder) out.glassBorder = scaleColorAlpha(out.glassBorder, 1 - norm * 0.3, 0.2)
  }
  return out
}

// 管理后台 CSS Token 亮度 + 层次对比调节(同时兼容浅色侧栏与深色侧栏主题)
export const ADMIN_TONAL_TOKEN_KEYS = Object.freeze([
  '--t-bg-page',
  '--t-bg-surface',
  '--t-bg-surface-alt',
  '--t-text-primary',
  '--t-text-secondary',
  '--t-text-muted',
  '--t-border',
  '--t-border-light',
  '--t-table-header-bg',
  '--t-table-header-text',
  '--t-table-stripe-bg',
  '--t-sidebar-bg',
  '--t-sidebar-bg-sub',
  '--t-sidebar-text',
  '--t-sidebar-text-active',
  '--t-sidebar-logo-bg',
  '--t-sidebar-logo-text',
])

export const applyTonalAdjustToAdminTokens = (
  baseTokens,
  isDark,
  brightness = DEFAULT_THEME_BRIGHTNESS,
  contrastLevel = DEFAULT_THEME_CONTRAST,
) => {
  const b = normalizeThemeBrightness(brightness)
  const c = normalizeThemeContrast(contrastLevel)
  // 亮度 <= 100% 由全屏压暗调光层统一压低整体亮度; 此处仅处理 >100% 提亮与层次对比度偏移
  if (!baseTokens || (b <= 100 && c === 100)) return {}

  const out = { ...baseTokens }
  const shiftVar = (key, target, ratio) => {
    if (out[key]) out[key] = shiftColor(out[key], target, ratio)
  }
  const darkPage = Boolean(isDark) || getLuminance(out['--t-bg-page']) < 128
  const darkSidebar = getLuminance(out['--t-sidebar-bg']) < 128

  // 1. 护眼亮度(>100% 提亮, <100% 由整屏调光层接管)
  if (b > 100) {
    const delta = (b - 100) / 100
    if (!darkPage) {
      const white = [255, 255, 255]
      const surfT = Math.min(0.68, delta * 2.2)
      shiftVar('--t-bg-page', white, surfT)
      shiftVar('--t-bg-surface', white, Math.min(0.85, surfT * 1.12))
      shiftVar('--t-bg-surface-alt', white, surfT * 0.86)
      shiftVar('--t-table-header-bg', white, surfT * 0.86)
      shiftVar('--t-table-stripe-bg', white, surfT * 0.94)
      shiftVar('--t-border', white, delta * 0.45)
      shiftVar('--t-border-light', white, delta * 0.45)
    } else {
      const liftTarget = mixRgbChannels([190, 200, 215], parseColor(out['--t-text-primary']), 0.3)
      const surfT = Math.min(0.32, delta * 0.95)
      shiftVar('--t-bg-page', liftTarget, surfT)
      shiftVar('--t-bg-surface', liftTarget, surfT * 1.1)
      shiftVar('--t-bg-surface-alt', liftTarget, surfT * 1.06)
      shiftVar('--t-table-header-bg', liftTarget, surfT * 1.06)
      shiftVar('--t-table-stripe-bg', liftTarget, surfT * 1.04)
      shiftVar('--t-border', liftTarget, Math.min(0.36, delta * 0.85))
      shiftVar('--t-border-light', liftTarget, Math.min(0.36, delta * 0.85))
    }

    if (!darkSidebar) {
      const white = [255, 255, 255]
      const surfT = Math.min(0.64, delta * 2.0)
      shiftVar('--t-sidebar-bg', white, surfT)
      shiftVar('--t-sidebar-bg-sub', white, surfT)
      shiftVar('--t-sidebar-logo-bg', white, surfT)
    } else {
      const liftTarget = [190, 200, 215]
      const surfT = Math.min(0.28, delta * 0.85)
      shiftVar('--t-sidebar-bg', liftTarget, surfT)
      shiftVar('--t-sidebar-bg-sub', liftTarget, surfT)
      shiftVar('--t-sidebar-logo-bg', liftTarget, surfT)
    }
  }

  // 2. 层次对比度(80%~135%): 仅靠色阶深浅分离与文字清晰度拉开层次, 不加粗边框
  if (c !== 100) {
    const delta = (c - 100) / 100
    if (!darkPage) {
      if (delta > 0) {
        const norm = delta / 0.35
        shiftVar('--t-bg-page', [184, 196, 216], norm * 0.46)
        shiftVar('--t-bg-surface', [255, 255, 255], norm * 0.72)
        shiftVar('--t-bg-surface-alt', [178, 191, 212], norm * 0.48)
        shiftVar('--t-table-header-bg', [180, 193, 214], norm * 0.46)
        shiftVar('--t-table-stripe-bg', [206, 216, 232], norm * 0.36)
        shiftVar('--t-text-primary', [10, 16, 30], norm * 0.48)
        shiftVar('--t-text-secondary', [22, 32, 50], norm * 0.52)
        shiftVar('--t-text-muted', [52, 66, 88], norm * 0.58)
        shiftVar('--t-table-header-text', [16, 24, 40], norm * 0.5)
        if (!darkSidebar) {
          shiftVar('--t-sidebar-bg', [174, 187, 208], norm * 0.52)
          shiftVar('--t-sidebar-bg-sub', [174, 187, 208], norm * 0.52)
          shiftVar('--t-sidebar-logo-bg', [174, 187, 208], norm * 0.52)
          shiftVar('--t-sidebar-text', [22, 32, 50], norm * 0.48)
          shiftVar('--t-sidebar-logo-text', [10, 16, 30], norm * 0.48)
        }
        if (out['--t-border']) out['--t-border'] = scaleColorAlpha(out['--t-border'], 1 + norm * 0.35, 0.24)
        if (out['--t-border-light']) out['--t-border-light'] = scaleColorAlpha(out['--t-border-light'], 1 + norm * 0.35, 0.2)
      } else {
        const norm = -delta / 0.2
        const pageRgb = parseColor(out['--t-bg-page'])
        shiftVar('--t-text-primary', [78, 90, 110], norm * 0.22)
        shiftVar('--t-text-secondary', [104, 116, 136], norm * 0.16)
        shiftVar('--t-bg-surface', pageRgb, norm * 0.36)
        if (!darkSidebar) {
          shiftVar('--t-sidebar-bg', pageRgb, norm * 0.32)
          shiftVar('--t-sidebar-bg-sub', pageRgb, norm * 0.32)
          shiftVar('--t-sidebar-logo-bg', pageRgb, norm * 0.32)
        }
      }
    } else if (delta > 0) {
      const norm = delta / 0.35
      shiftVar('--t-bg-page', [6, 9, 16], norm * 0.56)
      shiftVar('--t-bg-surface', [46, 58, 84], norm * 0.42)
      shiftVar('--t-bg-surface-alt', [52, 66, 94], norm * 0.4)
      shiftVar('--t-table-header-bg', [48, 62, 90], norm * 0.4)
      shiftVar('--t-table-stripe-bg', [36, 48, 72], norm * 0.34)
      shiftVar('--t-text-primary', [252, 253, 255], norm * 0.58)
      shiftVar('--t-text-secondary', [224, 234, 248], norm * 0.52)
      shiftVar('--t-text-muted', [182, 198, 222], norm * 0.56)
      shiftVar('--t-table-header-text', [236, 244, 255], norm * 0.52)
      shiftVar('--t-sidebar-bg', [4, 7, 13], norm * 0.58)
      shiftVar('--t-sidebar-bg-sub', [3, 5, 10], norm * 0.58)
      shiftVar('--t-sidebar-logo-bg', [4, 7, 13], norm * 0.58)
      shiftVar('--t-sidebar-text', [220, 232, 248], norm * 0.48)
      shiftVar('--t-sidebar-logo-text', [250, 252, 255], norm * 0.52)
      if (out['--t-border']) out['--t-border'] = scaleColorAlpha(out['--t-border'], 1 + norm * 0.35, 0.26)
      if (out['--t-border-light']) out['--t-border-light'] = scaleColorAlpha(out['--t-border-light'], 1 + norm * 0.35, 0.22)
    } else {
      const norm = -delta / 0.2
      const pageRgb = parseColor(out['--t-bg-page'])
      shiftVar('--t-text-primary', [168, 182, 204], norm * 0.26)
      shiftVar('--t-text-secondary', [142, 156, 178], norm * 0.18)
      shiftVar('--t-bg-surface', pageRgb, norm * 0.34)
      shiftVar('--t-sidebar-bg', pageRgb, norm * 0.3)
      shiftVar('--t-sidebar-bg-sub', pageRgb, norm * 0.3)
      shiftVar('--t-sidebar-logo-bg', pageRgb, norm * 0.3)
    }
  }

  return out
}

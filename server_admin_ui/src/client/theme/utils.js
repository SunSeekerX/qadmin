// 主题工具函数
import {
  parseColorWithAlpha,
  parseColor,
  getLuminance,
  shiftColor,
  applyBrightnessToPalette,
  applyContrastToPalette,
} from '../../shared/libs/theme_tonal_adjust.js'

export { parseColorWithAlpha, parseColor, getLuminance, shiftColor }
export const applyBrightnessToTheme = applyBrightnessToPalette
export const applyContrastToTheme = applyContrastToPalette

// hex 转 rgb 字符串
export const hexToRgb = (hex) => {
  const result = /^#?([a-f\d]{2})([a-f\d]{2})([a-f\d]{2})$/i.exec(hex)
  return result ? `${parseInt(result[1], 16)}, ${parseInt(result[2], 16)}, ${parseInt(result[3], 16)}` : '255, 255, 255'
}

// 根据背景色亮度返回文字颜色
export const getTagTextColor = (bgColor) => (getLuminance(bgColor || '#6b7280') > 160 ? '#1a1a1a' : '#ffffff')

const relativeLuminance = (rgb) =>
  rgb
    .map((value) => value / 255)
    .map((value) => (value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4))
    .reduce((sum, value, index) => sum + value * [0.2126, 0.7152, 0.0722][index], 0)

const actionBackground = (color) => {
  let rgb = parseColor(color)
  while (1.05 / (relativeLuminance(rgb) + 0.05) < 4.6) rgb = rgb.map((value) => Math.floor(value * 0.96))
  return `rgb(${rgb.join(',')})`
}

// Keep the visible glass hue when a popup needs an opaque surface.
export const compositeSurface = (surface, background) => {
  const channels = parseColor(surface)
  const base = parseColor(background)
  const match = surface.match(/^rgba\([^,]+,[^,]+,[^,]+,\s*([\d.]+)\s*\)$/)
  const alpha = match ? Number(match[1]) : 1
  return `rgb(${channels.map((value, index) => Math.round(value * alpha + base[index] * (1 - alpha))).join(',')})`
}

const readableForeground = (foreground, primary, backgrounds) => {
  const start = parseColor(compositeSurface(foreground, backgrounds[0]))
  const target = parseColor(primary)
  let channels = start
  for (let step = 0; step <= 20; step += 1) {
    channels = start.map((value, index) => Math.round(value + ((target[index] - value) * step) / 20))
    const text = relativeLuminance(channels)
    if (
      backgrounds.every((background) => {
        const surface = relativeLuminance(parseColor(background))
        return (Math.max(text, surface) + 0.05) / (Math.min(text, surface) + 0.05) >= 4.6
      })
    )
      break
  }
  return `rgb(${channels.join(',')})`
}

// 把 rgba 字符串的 alpha 抬到不低于 minAlpha,用于弹窗背景
export const clampAlpha = (rgba, minAlpha = 0.82) => {
  const m = rgba?.match(/rgba?\s*\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*(?:,\s*([\d.]+))?\s*\)/)
  if (!m) return rgba
  const a = m[4] !== undefined ? parseFloat(m[4]) : 1
  if (a >= minAlpha) return rgba
  return `rgba(${m[1]}, ${m[2]}, ${m[3]}, ${minAlpha})`
}

export const computeCssVars = (theme, isDark, isLightBg, morphology, themeKey = '') => {
  const t = theme
  const primaryRgb = hexToRgb(t.primary)
  const accentRgb = hexToRgb(t.accent)
  const lightBg = isLightBg
  const noBorder = morphology?.borderStyle === 'none' || morphology?.borderWidth === '0px'
  const primaryButtonBg = actionBackground(t.accent)
  const primaryButtonTop = actionBackground(
    `rgb(${parseColor(t.accent)
      .map((value) => Math.round(value + (255 - value) * 0.08))
      .join(', ')})`,
  )

  const vars = {
    '--glass-bg':
      t.glassBg ||
      (lightBg ? 'rgba(255,255,255,0.65)' : isDark ? `rgba(${primaryRgb}, 0.12)` : `rgba(${primaryRgb}, 0.15)`),
    '--glass-bg-dialog': compositeSurface(
      t.glassBg ||
        (lightBg ? 'rgba(255,255,255,0.65)' : isDark ? `rgba(${primaryRgb}, 0.12)` : `rgba(${primaryRgb}, 0.15)`),
      t.gradientStart,
    ),
    '--glass-border': t.glassBorder || (isDark ? `rgba(${accentRgb}, 0.2)` : `rgba(${accentRgb}, 0.35)`),
    '--glass-shadow': t.glassShadow ?? morphology?.shadow ?? '0 8px 32px rgba(0,0,0,0.15)',
    '--glass-blur': t.noBlur ? 'none' : `blur(${morphology?.blur ?? '20px'})`,
    '--text-primary': t.textPrimary,
    '--text-secondary': t.textSecondary,
    '--text-muted': t.textMuted || `rgba(${parseColor(t.textPrimary).join(',')},0.68)`,
    '--accent': t.accent,
    '--accent-end': t.accentEnd || t.secondary,
    '--primary': t.primary,
    '--secondary': t.secondary,
    '--sidebar-bg': t.sidebarBg || t.glassBg,
    '--topbar-bg': t.topbarBg || t.glassBg,
    '--card-hover-bg': t.cardHover || (lightBg ? 'rgba(255,255,255,0.85)' : `rgba(${primaryRgb}, 0.16)`),
    '--card-selected-bg': t.cardSelected || (lightBg ? 'rgba(37,99,235,0.08)' : `rgba(${accentRgb}, 0.18)`),
    '--border-strong': t.borderStrong || t.glassBorder || (isDark ? `rgba(${accentRgb}, 0.3)` : `rgba(${accentRgb}, 0.45)`),
    '--input-bg': t.inputBg || (lightBg ? 'rgba(255,255,255,0.5)' : isDark ? `rgba(${primaryRgb}, 0.15)` : `rgba(${primaryRgb}, 0.2)`),
    '--input-bg-focus':
      t.inputBgFocus ||
      (lightBg
        ? 'rgba(255,255,255,0.7)'
        : isDark
          ? `rgba(${primaryRgb}, 0.25)`
          : `rgba(${primaryRgb}, 0.3)`),
    '--input-border-focus': t.accent,
    '--input-ring': lightBg ? `rgba(${accentRgb}, 0.2)` : 'rgba(255, 255, 255, 0.1)',
    '--btn-bg': lightBg
      ? noBorder
        ? 'rgba(0,0,0,0.06)'
        : 'rgba(255,255,255,0.4)'
      : isDark
        ? `rgba(${primaryRgb}, 0.2)`
        : `rgba(${primaryRgb}, 0.25)`,
    '--btn-bg-hover': lightBg
      ? noBorder
        ? 'rgba(0,0,0,0.1)'
        : 'rgba(255,255,255,0.6)'
      : isDark
        ? `rgba(${primaryRgb}, 0.3)`
        : `rgba(${primaryRgb}, 0.35)`,
    '--btn-bg-active':
      t.tabActiveBg || (lightBg ? 'white' : isDark ? `rgba(${accentRgb}, 0.35)` : `rgba(${accentRgb}, 0.4)`),
    '--btn-active-color': t.tabActiveColor || (lightBg ? t.primary : t.textPrimary),
    '--btn-active-shadow': t.tabActiveShadow || 'none',
    '--btn-primary-color': '#ffffff',
    '--btn-primary-bg': primaryButtonBg,
    '--btn-primary-top': primaryButtonTop,
    '--progress-bg': lightBg ? 'rgba(0,0,0,0.06)' : isDark ? `rgba(${primaryRgb}, 0.15)` : `rgba(${primaryRgb}, 0.2)`,
    '--card-item-bg': t.surfaceSub || (lightBg ? 'rgba(0,0,0,0.04)' : isDark ? `rgba(${primaryRgb}, 0.1)` : `rgba(${primaryRgb}, 0.12)`),
    '--tag-bg': t.surfaceSub || (lightBg ? 'rgba(0,0,0,0.06)' : 'rgba(0,0,0,0.3)'),
    '--code-bg': t.codeBg || (lightBg ? 'rgba(0,0,0,0.06)' : 'rgba(0,0,0,0.2)'),
    '--code-bg-hover': t.codeBgHover || (lightBg ? 'rgba(0,0,0,0.1)' : 'rgba(0,0,0,0.3)'),
    '--border-color': t.glassBorder || (lightBg ? 'rgba(0,0,0,0.1)' : 'rgba(255,255,255,0.1)'),
    '--shimmer-color': lightBg ? `rgba(${accentRgb}, 0.18)` : `rgba(${accentRgb}, 0.12)`,
    '--stat-total': lightBg ? '#1d4ed8' : '#93c5fd',
    '--stat-purple': lightBg ? '#7c3aed' : '#c4b5fd',
    '--stat-orange': lightBg ? '#ea580c' : '#fdba74',
    '--stat-pink': lightBg ? '#db2777' : '#f9a8d4',
    '--stat-cyan': lightBg ? '#0891b2' : '#67e8f9',
    '--stat-teal': lightBg ? '#0d9488' : '#5eead4',
    '--stat-blue': lightBg ? '#2563eb' : '#93c5fd',
    '--stat-emerald': lightBg ? '#059669' : '#6ee7b7',
    '--stat-yellow': lightBg ? '#ca8a04' : '#fde047',
    '--stat-green': lightBg ? '#16a34a' : '#86efac',
    '--stat-red': lightBg ? '#dc2626' : '#fca5a5',
    '--status-green-bg': lightBg ? 'rgba(22, 163, 74, 0.15)' : 'rgba(52, 211, 153, 0.3)',
    '--status-red-bg': lightBg ? 'rgba(220, 38, 38, 0.15)' : 'rgba(248, 113, 113, 0.3)',
    '--status-amber-bg': lightBg ? 'rgba(202, 138, 4, 0.15)' : 'rgba(251, 191, 36, 0.3)',
    '--status-blue-bg': lightBg ? 'rgba(37, 99, 235, 0.15)' : 'rgba(147, 197, 253, 0.3)',
    '--status-gray-bg': lightBg ? 'rgba(107, 114, 128, 0.15)' : 'rgba(209, 213, 219, 0.3)',
    '--stat-gray': lightBg ? '#6b7280' : '#d1d5db',
    '--scrollbar-track': t.scrollbarTrack || 'rgba(255, 255, 255, 0.05)',
    '--scrollbar-thumb': t.scrollbarThumb || 'rgba(255, 255, 255, 0.25)',
    '--scrollbar-thumb-hover': t.scrollbarThumbHover || 'rgba(255, 255, 255, 0.4)',
    '--t-radius-sm': morphology?.radiusSm ?? '8px',
    '--t-radius': morphology?.radius ?? '14px',
    '--t-radius-lg': morphology?.radiusLg ?? '20px',
    '--t-shadow-sm': morphology?.shadowSm ?? '0 2px 8px rgba(0,0,0,0.08)',
    '--t-shadow': morphology?.shadow ?? '0 8px 32px rgba(0,0,0,0.15)',
    '--t-transition': morphology?.transition ?? '0.3s',
    '--t-border-width': morphology?.borderWidth ?? '1px',
    '--t-border-style': morphology?.borderStyle ?? 'solid',
    '--t-font-weight': morphology?.fontWeight ?? '500',
    '--t-blur': t.noBlur ? '0px' : (morphology?.blur ?? '20px'),
  }

  if (themeKey === 'eye_care') {
    if (isDark) {
      Object.assign(vars, {
        '--glass-bg-dialog': t.glassBg,
        '--btn-bg': t.surfaceSub || '#222B3F',
        '--btn-bg-hover': t.cardHover || '#2A354D',
        '--btn-bg-active': t.tabActiveBg || 'rgba(96, 165, 250, 0.18)',
        '--btn-active-color': t.tabActiveColor || '#73B3FF',
        '--btn-active-shadow': t.tabActiveShadow || 'none',
        '--input-bg': t.inputBg || '#0E131E',
        '--input-bg-focus': t.inputBgFocus || '#172033',
        '--input-ring': 'rgba(96, 165, 250, 0.24)',
        '--card-item-bg': t.surfaceSub || '#222B3F',
        '--progress-bg': 'rgba(148, 174, 214, 0.16)',
        '--code-bg': t.codeBg || '#111723',
        '--code-bg-hover': t.codeBgHover || '#192234',
        '--tag-bg': t.surfaceSub || '#222B3F',
        '--border-color': t.glassBorder || 'rgba(148, 174, 214, 0.145)',
        '--text-muted': t.textMuted || '#7F91AB',
        '--stat-green': '#4ADE80',
        '--stat-emerald': '#4ADE80',
        '--stat-blue': '#60A5FA',
        '--stat-total': '#60A5FA',
        '--stat-cyan': '#56CCF2',
        '--stat-teal': '#56CCF2',
        '--stat-yellow': '#FCD34D',
        '--stat-orange': '#FBBF24',
        '--stat-red': '#FB7185',
        '--stat-purple': '#C4B5FD',
        '--status-green-bg': 'rgba(74, 222, 128, 0.16)',
        '--status-red-bg': 'rgba(251, 113, 133, 0.18)',
        '--status-amber-bg': 'rgba(252, 211, 77, 0.16)',
        '--status-blue-bg': 'rgba(96, 165, 250, 0.18)',
        '--status-gray-bg': 'rgba(148, 174, 214, 0.16)',
      })
    } else {
      Object.assign(vars, {
        '--glass-bg-dialog': t.glassBg,
        '--btn-bg': shiftColor(t.surfaceSub || '#E7ECF4', [255, 255, 255], 0.22),
        '--btn-bg-hover': shiftColor(t.surfaceSub || '#E7ECF4', [15, 23, 42], 0.045),
        '--btn-bg-active': t.tabActiveBg || 'rgba(37, 99, 235, 0.11)',
        '--btn-active-color': t.tabActiveColor || '#1D4ED8',
        '--btn-active-shadow': t.tabActiveShadow || 'none',
        '--input-bg': t.inputBg || '#E5E9F1',
        '--input-bg-focus': t.inputBgFocus || '#F8FAFD',
        '--input-ring': 'rgba(37, 99, 235, 0.16)',
        '--card-item-bg': t.surfaceSub || '#E7ECF4',
        '--progress-bg': 'rgba(15, 23, 42, 0.08)',
        '--code-bg': t.codeBg || '#EAEFF6',
        '--code-bg-hover': t.codeBgHover || '#E2E8F2',
        '--tag-bg': t.surfaceSub || '#E7ECF4',
        '--border-color': t.glassBorder || 'rgba(15, 23, 42, 0.09)',
        '--text-muted': t.textMuted || '#748096',
        '--stat-green': '#0E8A5D',
        '--stat-emerald': '#0E8A5D',
        '--stat-blue': '#2563EB',
        '--stat-total': '#1D4ED8',
        '--stat-cyan': '#0369A1',
        '--stat-teal': '#0F766E',
        '--stat-yellow': '#B45309',
        '--stat-orange': '#C2410C',
        '--stat-red': '#C81E1E',
        '--stat-purple': '#6D28D9',
        '--status-green-bg': 'rgba(14, 138, 93, 0.12)',
        '--status-red-bg': 'rgba(200, 30, 30, 0.11)',
        '--status-amber-bg': 'rgba(180, 83, 9, 0.12)',
        '--status-blue-bg': 'rgba(37, 99, 235, 0.11)',
        '--status-gray-bg': 'rgba(100, 116, 139, 0.12)',
      })
    }
  }

  if (themeKey === 'liquid_glass') {
    if (isDark) {
      Object.assign(vars, {
        '--glass-bg-dialog': 'rgba(22, 32, 48, 0.92)',
        '--btn-bg': 'rgba(255, 255, 255, 0.1)',
        '--btn-bg-hover': 'rgba(255, 255, 255, 0.16)',
        '--btn-bg-active': 'rgba(10, 132, 255, 0.28)',
        '--btn-active-color': '#7adbff',
        '--btn-active-shadow':
          '0 4px 16px rgba(10, 132, 255, 0.25), inset 0 1px 0 rgba(200, 230, 255, 0.14)',
        '--input-bg': 'rgba(255, 255, 255, 0.08)',
        '--input-bg-focus': 'rgba(255, 255, 255, 0.12)',
        '--input-ring': 'rgba(10, 132, 255, 0.28)',
        '--card-item-bg': 'rgba(255, 255, 255, 0.08)',
        '--progress-bg': 'rgba(255, 255, 255, 0.08)',
        '--code-bg': 'rgba(0, 0, 0, 0.28)',
        '--code-bg-hover': 'rgba(0, 0, 0, 0.36)',
        '--tag-bg': 'rgba(255, 255, 255, 0.1)',
        '--border-color': 'rgba(180, 210, 255, 0.22)',
        '--text-muted': 'rgba(194, 208, 230, 0.62)',
      })
    } else {
      Object.assign(vars, {
        '--glass-bg-dialog': 'rgba(255, 255, 255, 0.9)',
        '--btn-bg': 'rgba(255, 255, 255, 0.55)',
        '--btn-bg-hover': 'rgba(255, 255, 255, 0.78)',
        '--btn-bg-active': 'rgba(0, 122, 255, 0.16)',
        '--btn-active-color': '#0066d6',
        '--btn-active-shadow':
          '0 4px 14px rgba(0, 122, 255, 0.18), inset 0 1px 0 rgba(255, 255, 255, 0.75)',
        '--input-bg': 'rgba(255, 255, 255, 0.58)',
        '--input-bg-focus': 'rgba(255, 255, 255, 0.82)',
        '--input-ring': 'rgba(0, 122, 255, 0.22)',
        '--card-item-bg': 'rgba(255, 255, 255, 0.42)',
        '--progress-bg': 'rgba(15, 40, 80, 0.08)',
        '--code-bg': 'rgba(15, 40, 80, 0.06)',
        '--code-bg-hover': 'rgba(15, 40, 80, 0.1)',
        '--tag-bg': 'rgba(255, 255, 255, 0.5)',
        '--border-color': 'rgba(160, 175, 195, 0.38)',
        '--text-muted': 'rgba(30, 45, 70, 0.62)',
      })
    }
  }

  const surfaces = [t.gradientStart, t.gradientMid, t.gradientEnd].filter(Boolean).flatMap((background) => [
    compositeSurface(vars['--glass-bg'], background),
    compositeSurface(vars['--glass-bg-dialog'], background),
  ])
  const panels = surfaces.flatMap((surface) => [surface, compositeSurface(vars['--card-item-bg'], surface)])
  const controlBackgrounds = panels.flatMap((surface) => [
    surface,
    ...['--input-bg', '--input-bg-focus', '--btn-bg', '--btn-bg-hover'].map((key) => compositeSurface(vars[key], surface)),
  ])
  vars['--text-secondary'] = readableForeground(t.textSecondary, t.textPrimary, controlBackgrounds)
  vars['--text-muted'] = readableForeground(vars['--text-muted'], t.textPrimary, controlBackgrounds)
  vars['--control-selected-color'] = readableForeground(t.primary, t.textPrimary, [
    compositeSurface(`rgba(${primaryRgb},0.1)`, vars['--glass-bg-dialog']),
  ])
  vars['--client-control-focus'] = readableForeground(t.accent, t.textPrimary, controlBackgrounds)

  const scaleLengths = (value, scale) => value.replace(/-?\d*\.?\d+px/g, (length) => `calc(${length} * var(${scale}, 1))`)
  for (const key of ['--t-radius-sm', '--t-radius', '--t-radius-lg']) {
    vars[key] = scaleLengths(vars[key], '--client-radius-scale')
  }
  vars['--t-border-width'] = scaleLengths(vars['--t-border-width'], '--client-border-scale')
  for (const key of ['--glass-shadow', '--t-shadow-sm', '--t-shadow', '--btn-active-shadow']) {
    vars[key] = scaleLengths(vars[key], '--client-shadow-scale')
  }
  return vars
}

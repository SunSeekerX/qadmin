// 主题工具函数

// hex 转 rgb 字符串
export const hexToRgb = (hex) => {
  const result = /^#?([a-f\d]{2})([a-f\d]{2})([a-f\d]{2})$/i.exec(hex)
  return result ? `${parseInt(result[1], 16)}, ${parseInt(result[2], 16)}, ${parseInt(result[3], 16)}` : '255, 255, 255'
}

// 解析颜色为 [r, g, b] 数组,支持 hex(#rgb/#rrggbb),rgb(),rgba()
export const parseColor = (color) => {
  if (!color) return [128, 128, 128]
  // hex 格式
  if (color.startsWith('#')) {
    // 完整 hex (#rrggbb)
    const fullHex = /^#?([a-f\d]{2})([a-f\d]{2})([a-f\d]{2})$/i.exec(color)
    if (fullHex) return [parseInt(fullHex[1], 16), parseInt(fullHex[2], 16), parseInt(fullHex[3], 16)]
    // 简写 hex (#rgb)
    const shortHex = /^#?([a-f\d])([a-f\d])([a-f\d])$/i.exec(color)
    if (shortHex)
      return [
        parseInt(shortHex[1] + shortHex[1], 16),
        parseInt(shortHex[2] + shortHex[2], 16),
        parseInt(shortHex[3] + shortHex[3], 16),
      ]
    return [128, 128, 128]
  }
  // rgb/rgba 格式
  const rgbMatch = color.match(/rgba?\s*\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)/)
  if (rgbMatch) return [parseInt(rgbMatch[1]), parseInt(rgbMatch[2]), parseInt(rgbMatch[3])]
  return [128, 128, 128]
}

export const getLuminance = (color) => {
  const rgb = parseColor(color)
  return (rgb[0] * 299 + rgb[1] * 587 + rgb[2] * 114) / 1000
}

// 根据背景色亮度返回文字颜色
export const getTagTextColor = (bgColor) => (getLuminance(bgColor || '#6b7280') > 160 ? '#1a1a1a' : '#ffffff')

const relativeLuminance = (rgb) => rgb.map(value => value / 255).map(value => value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4).reduce((sum, value, index) => sum + value * [0.2126, 0.7152, 0.0722][index], 0)

const actionBackground = (color) => {
  let rgb = parseColor(color)
  while (1.05 / (relativeLuminance(rgb) + 0.05) < 4.6) rgb = rgb.map(value => Math.floor(value * 0.96))
  return `rgb(${rgb.join(',')})`
}

// Keep the visible glass hue when a popup needs an opaque surface.
const compositeSurface = (surface, background) => {
  const channels = parseColor(surface), base = parseColor(background)
  const match = surface.match(/^rgba\([^,]+,[^,]+,[^,]+,\s*([\d.]+)\s*\)$/)
  const alpha = match ? Number(match[1]) : 1
  return `rgb(${channels.map((value, index) => Math.round(value * alpha + base[index] * (1 - alpha))).join(',')})`
}

const readableForeground = (foreground, primary, backgrounds) => {
  const start = parseColor(compositeSurface(foreground, backgrounds[0])), target = parseColor(primary)
  let channels = start
  for (let step = 0; step <= 20; step += 1) {
    channels = start.map((value, index) => Math.round(value + (target[index] - value) * step / 20))
    const text = relativeLuminance(channels)
    if (backgrounds.every(background => {
      const surface = relativeLuminance(parseColor(background))
      return (Math.max(text, surface) + 0.05) / (Math.min(text, surface) + 0.05) >= 4.6
    })) break
  }
  return `rgb(${channels.join(',')})`
}

// 把 rgba 字符串的 alpha 抬到不低于 minAlpha,用于弹窗背景(页面卡片底下是实色渐变,
// glassBg 半透明没问题;弹窗底下是 bg-black/50 遮罩,双层半透明导致内容穿透)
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

  const vars = {
    // 玻璃态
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
    // 文字
    '--text-primary': t.textPrimary,
    '--text-secondary': t.textSecondary,
    '--text-muted': `rgba(${parseColor(t.textPrimary).join(',')},0.68)`,
    // 主题色
    '--accent': t.accent,
    '--primary': t.primary,
    '--secondary': t.secondary,
    // 输入框
    '--input-bg': lightBg ? 'rgba(255,255,255,0.5)' : isDark ? `rgba(${primaryRgb}, 0.15)` : `rgba(${primaryRgb}, 0.2)`,
    '--input-bg-focus': lightBg
      ? 'rgba(255,255,255,0.7)'
      : isDark
        ? `rgba(${primaryRgb}, 0.25)`
        : `rgba(${primaryRgb}, 0.3)`,
    '--input-border-focus': t.accent,
    '--input-ring': lightBg ? `rgba(${accentRgb}, 0.2)` : 'rgba(255, 255, 255, 0.1)',
    // 按钮(无边框主题用更深背景补偿边界感)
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
    '--btn-primary-bg': actionBackground(t.accent),
    // 进度条/卡片
    '--progress-bg': lightBg ? 'rgba(0,0,0,0.06)' : isDark ? `rgba(${primaryRgb}, 0.15)` : `rgba(${primaryRgb}, 0.2)`,
    '--card-item-bg': lightBg ? 'rgba(0,0,0,0.04)' : isDark ? `rgba(${primaryRgb}, 0.1)` : `rgba(${primaryRgb}, 0.12)`,
    '--tag-bg': lightBg ? 'rgba(0,0,0,0.06)' : 'rgba(0,0,0,0.3)',
    '--code-bg': lightBg ? 'rgba(0,0,0,0.06)' : 'rgba(0,0,0,0.2)',
    '--code-bg-hover': lightBg ? 'rgba(0,0,0,0.1)' : 'rgba(0,0,0,0.3)',
    '--border-color': lightBg ? 'rgba(0,0,0,0.1)' : 'rgba(255,255,255,0.1)',
    // 刷新闪光
    '--shimmer-color': lightBg ? `rgba(${accentRgb}, 0.18)` : `rgba(${accentRgb}, 0.12)`,
    // 统计数字颜色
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
    // 状态标签背景
    '--status-green-bg': lightBg ? 'rgba(22, 163, 74, 0.15)' : 'rgba(52, 211, 153, 0.3)',
    '--status-red-bg': lightBg ? 'rgba(220, 38, 38, 0.15)' : 'rgba(248, 113, 113, 0.3)',
    '--status-amber-bg': lightBg ? 'rgba(202, 138, 4, 0.15)' : 'rgba(251, 191, 36, 0.3)',
    '--status-blue-bg': lightBg ? 'rgba(37, 99, 235, 0.15)' : 'rgba(147, 197, 253, 0.3)',
    '--status-gray-bg': lightBg ? 'rgba(107, 114, 128, 0.15)' : 'rgba(209, 213, 219, 0.3)',
    '--stat-gray': lightBg ? '#6b7280' : '#d1d5db',
    // 滚动条
    '--scrollbar-track': t.scrollbarTrack || 'rgba(255, 255, 255, 0.05)',
    '--scrollbar-thumb': t.scrollbarThumb || 'rgba(255, 255, 255, 0.25)',
    '--scrollbar-thumb-hover': t.scrollbarThumbHover || 'rgba(255, 255, 255, 0.4)',
    // 形态 token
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

  // liquid_glass: 控件变量写进 cssVars(会挂 html style), 才能压过默认值;
  // 只写 theme_fx 选择器会被行内变量盖掉(CuteSelect/Pagination/t-item-bg 等吃变量)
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

  const surfaces = [t.gradientStart, t.gradientMid, t.gradientEnd].filter(Boolean).flatMap(background => [compositeSurface(vars['--glass-bg'], background), compositeSurface(vars['--glass-bg-dialog'], background)])
  const panels = surfaces.flatMap(surface => [surface, compositeSurface(vars['--card-item-bg'], surface)])
  const controlBackgrounds = panels.flatMap(surface => [surface, ...['--input-bg', '--input-bg-focus', '--btn-bg', '--btn-bg-hover'].map(key => compositeSurface(vars[key], surface))])
  vars['--text-secondary'] = readableForeground(t.textSecondary, t.textPrimary, controlBackgrounds)
  vars['--text-muted'] = readableForeground(vars['--text-muted'], t.textPrimary, controlBackgrounds)
  vars['--control-selected-color'] = readableForeground(t.primary, t.textPrimary, [compositeSurface(`rgba(${primaryRgb},0.1)`, vars['--glass-bg-dialog'])])
  vars['--client-control-focus'] = readableForeground(t.accent, t.textPrimary, controlBackgrounds)

  // 形态跟随界面密度, 各主题原有配色/无边框语义保持不变.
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

// 主题工具函数

// hex 转 rgb 字符串
export const hexToRgb = (hex) => {
  const result = /^#?([a-f\d]{2})([a-f\d]{2})([a-f\d]{2})$/i.exec(hex)
  return result ? `${parseInt(result[1], 16)}, ${parseInt(result[2], 16)}, ${parseInt(result[3], 16)}` : '255, 255, 255'
}

// 解析颜色为 [r, g, b] 数组，支持 hex（#rgb/#rrggbb）、rgb()、rgba()
export const parseColor = (color) => {
  if (!color) return [128, 128, 128]
  // hex 格式
  if (color.startsWith('#')) {
    // 完整 hex (#rrggbb)
    const fullHex = /^#?([a-f\d]{2})([a-f\d]{2})([a-f\d]{2})$/i.exec(color)
    if (fullHex) return [parseInt(fullHex[1], 16), parseInt(fullHex[2], 16), parseInt(fullHex[3], 16)]
    // 简写 hex (#rgb)
    const shortHex = /^#?([a-f\d])([a-f\d])([a-f\d])$/i.exec(color)
    if (shortHex) return [parseInt(shortHex[1] + shortHex[1], 16), parseInt(shortHex[2] + shortHex[2], 16), parseInt(shortHex[3] + shortHex[3], 16)]
    return [128, 128, 128]
  }
  // rgb/rgba 格式
  const rgbMatch = color.match(/rgba?\s*\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)/)
  if (rgbMatch) return [parseInt(rgbMatch[1]), parseInt(rgbMatch[2]), parseInt(rgbMatch[3])]
  return [128, 128, 128]
}

// 计算颜色亮度 (0-255)
export const getLuminance = (color) => {
  const rgb = parseColor(color)
  return (rgb[0] * 299 + rgb[1] * 587 + rgb[2] * 114) / 1000
}

// 根据背景色亮度返回文字颜色
export const getTagTextColor = (bgColor) => getLuminance(bgColor || '#6b7280') > 160 ? '#1a1a1a' : '#ffffff'

// 把 rgba 字符串的 alpha 抬到不低于 minAlpha，用于弹窗背景（页面卡片底下是实色渐变，
// glassBg 半透明没问题；弹窗底下是 bg-black/50 遮罩，双层半透明导致内容穿透）
export const clampAlpha = (rgba, minAlpha = 0.82) => {
  const m = rgba?.match(/rgba?\s*\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*(?:,\s*([\d.]+))?\s*\)/)
  if (!m) return rgba
  const a = m[4] !== undefined ? parseFloat(m[4]) : 1
  if (a >= minAlpha) return rgba
  return `rgba(${m[1]}, ${m[2]}, ${m[3]}, ${minAlpha})`
}

// 计算 CSS 变量
export const computeCssVars = (theme, isDark, isLightBg, morphology) => {
  const t = theme
  const primaryRgb = hexToRgb(t.primary)
  const accentRgb = hexToRgb(t.accent)
  const lightBg = isLightBg
  const noBorder = morphology?.borderStyle === 'none' || morphology?.borderWidth === '0px'

  return {
    // 玻璃态
    '--glass-bg': t.glassBg || (lightBg ? 'rgba(255,255,255,0.65)' : (isDark ? `rgba(${primaryRgb}, 0.12)` : `rgba(${primaryRgb}, 0.15)`)),
    '--glass-bg-dialog': clampAlpha(t.glassBg || (lightBg ? 'rgba(255,255,255,0.65)' : (isDark ? `rgba(${primaryRgb}, 0.12)` : `rgba(${primaryRgb}, 0.15)`)), 0.82),
    '--glass-border': t.glassBorder || (isDark ? `rgba(${accentRgb}, 0.2)` : `rgba(${accentRgb}, 0.35)`),
    '--glass-shadow': t.glassShadow ?? (morphology?.shadow ?? '0 8px 32px rgba(0,0,0,0.15)'),
    '--glass-blur': t.noBlur ? 'none' : `blur(${morphology?.blur ?? '20px'})`,
    // 文字
    '--text-primary': t.textPrimary,
    '--text-secondary': t.textSecondary,
    '--text-muted': lightBg ? 'rgba(0,0,0,0.4)' : (isDark ? 'rgba(255,255,255,0.5)' : 'rgba(255,255,255,0.6)'),
    // 主题色
    '--accent': t.accent,
    '--primary': t.primary,
    '--secondary': t.secondary,
    // 输入框
    '--input-bg': lightBg ? 'rgba(255,255,255,0.5)' : (isDark ? `rgba(${primaryRgb}, 0.15)` : `rgba(${primaryRgb}, 0.2)`),
    '--input-bg-focus': lightBg ? 'rgba(255,255,255,0.7)' : (isDark ? `rgba(${primaryRgb}, 0.25)` : `rgba(${primaryRgb}, 0.3)`),
    '--input-border-focus': t.accent,
    '--input-ring': lightBg ? `rgba(${accentRgb}, 0.2)` : 'rgba(255, 255, 255, 0.1)',
    // 按钮（无边框主题用更深背景补偿边界感）
    '--btn-bg': lightBg ? (noBorder ? 'rgba(0,0,0,0.06)' : 'rgba(255,255,255,0.4)') : (isDark ? `rgba(${primaryRgb}, 0.2)` : `rgba(${primaryRgb}, 0.25)`),
    '--btn-bg-hover': lightBg ? (noBorder ? 'rgba(0,0,0,0.1)' : 'rgba(255,255,255,0.6)') : (isDark ? `rgba(${primaryRgb}, 0.3)` : `rgba(${primaryRgb}, 0.35)`),
    '--btn-bg-active': t.tabActiveBg || (lightBg ? 'white' : (isDark ? `rgba(${accentRgb}, 0.35)` : `rgba(${accentRgb}, 0.4)`)),
    '--btn-active-color': t.tabActiveColor || (lightBg ? t.primary : t.textPrimary),
    '--btn-active-shadow': t.tabActiveShadow || 'none',
    '--btn-primary-color': getLuminance(t.accent) > 180 ? t.secondary : 'white',
    // 进度条/卡片
    '--progress-bg': lightBg ? 'rgba(0,0,0,0.06)' : (isDark ? `rgba(${primaryRgb}, 0.15)` : `rgba(${primaryRgb}, 0.2)`),
    '--card-item-bg': lightBg ? 'rgba(0,0,0,0.04)' : (isDark ? `rgba(${primaryRgb}, 0.1)` : `rgba(${primaryRgb}, 0.12)`),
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
}

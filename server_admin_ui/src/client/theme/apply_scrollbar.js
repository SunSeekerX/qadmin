// 滚动条主题
// 页面渐变必须在内容根 div(bgStyle,随 min-h-screen 长高); html/body 被 height:100% 锁视口,不能扛整页背景
// html/body 只铺滑轨用的实色近似(视口 gutter 一条), neonHK 透明让 BgLayer 图片可见
// 动态 style 每次 append 到 head 末尾,避免 theme.css 同选择器盖掉 scrollbar-color

const STYLE_ID = 'client-scrollbar-theme'

const LIGHT_THUMB = '#c1c1c1'
const LIGHT_HOVER = '#a1a1a1'
const DARK_THUMB = '#4b5563'
const DARK_HOVER = '#6b7280'

// Firefox scrollbar-color 第二参 / 视口 gutter 实色(取渐变端点,接近页面主色)
export const solidTrackColor = (themeKey, palette, isDark) => {
  if (!palette) return isDark ? '#111827' : '#f5f5f5'
  if (themeKey === 'neonHK') {
    return palette.gradientEnd || palette.gradientStart || (isDark ? '#0d0a18' : '#fff5f7')
  }
  return palette.gradientEnd || palette.gradientStart || (isDark ? '#111827' : '#f5f5f5')
}

export const applyClientScrollbarTheme = (palette, isDark = false, themeKey = '') => {
  if (typeof document === 'undefined') return

  const isNeon = themeKey === 'neonHK'
  const trackSolid = solidTrackColor(themeKey, palette, isDark)
  const thumb = isDark ? DARK_THUMB : LIGHT_THUMB
  const hover = isDark ? DARK_HOVER : LIGHT_HOVER

  const root = document.documentElement
  root.style.colorScheme = isDark ? 'dark' : 'light'

  // neonHK: html/body 透明, BgLayer 可见
  // 其它: 只铺 gutter 实色,整页渐变仍在页面根 div
  if (isNeon) {
    root.style.background = 'transparent'
    root.style.backgroundColor = 'transparent'
    if (document.body) {
      document.body.style.background = 'transparent'
      document.body.style.backgroundColor = 'transparent'
    }
  } else {
    root.style.background = trackSolid
    root.style.backgroundColor = trackSolid
    if (document.body) {
      document.body.style.background = trackSolid
      document.body.style.backgroundColor = trackSolid
    }
  }

  let el = document.getElementById(STYLE_ID)
  if (!el) {
    el = document.createElement('style')
    el.id = STYLE_ID
  }
  // 移到 head 末尾,保证盖过 theme.css 静态规则
  document.head.appendChild(el)

  const rootBg = isNeon ? 'transparent' : trackSolid

  el.textContent = `
html[data-client-theme] {
  --viewport-track: ${trackSolid};
  --viewport-thumb: ${thumb};
  color-scheme: ${isDark ? 'dark' : 'light'} !important;
  background: ${rootBg};
  background-color: ${rootBg};
  scrollbar-gutter: stable;
  scrollbar-width: thin;
  scrollbar-color: ${thumb} ${trackSolid};
}
html[data-client-theme] body {
  background: ${rootBg};
  background-color: ${rootBg};
}
html[data-client-theme]::-webkit-scrollbar,
html[data-client-theme] *::-webkit-scrollbar {
  width: 16px;
  height: 16px;
  background: transparent;
}
html[data-client-theme]::-webkit-scrollbar-track,
html[data-client-theme] *::-webkit-scrollbar-track,
html[data-client-theme]::-webkit-scrollbar-track-piece,
html[data-client-theme] *::-webkit-scrollbar-track-piece {
  background: transparent;
}
html[data-client-theme]::-webkit-scrollbar-thumb,
html[data-client-theme] *::-webkit-scrollbar-thumb {
  background-color: ${thumb};
  border-radius: 8px;
  border: 4px solid transparent;
  background-clip: padding-box;
}
html[data-client-theme]::-webkit-scrollbar-thumb:hover,
html[data-client-theme] *::-webkit-scrollbar-thumb:hover {
  background-color: ${hover};
}
html[data-client-theme]::-webkit-scrollbar-corner,
html[data-client-theme] *::-webkit-scrollbar-corner {
  background: transparent;
}
`.trim()
}

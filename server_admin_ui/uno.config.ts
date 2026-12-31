import { defineConfig, presetUno, presetIcons, presetTypography, transformerDirectives, transformerVariantGroup } from 'unocss'
import type { CSSEntries, Postprocessor } from 'unocss'

// UnoCSS presetUno 无法在编译期拆解 CSS 变量 RGB, 对 bg-[var(--...)]/5、bg-t-surface-alt/70 等会静默丢弃透明度变成 100% 实心色.
// 统一改写为原生 color-mix(in srgb, var(--...) N%, transparent), 全明暗/毛玻璃主题与任意透明度修饰符均生效.
const CSS_VAR_COLOR_PROPS = new Set([
  'background-color',
  'color',
  'border-color',
  'border-top-color',
  'border-right-color',
  'border-bottom-color',
  'border-left-color',
  'border-inline-color',
  'border-block-color',
  'outline-color',
  'text-decoration-color',
  'caret-color',
  'accent-color',
  'fill',
  'stroke',
  '--un-ring-color',
  '--un-ring-offset-color',
  '--un-shadow-color',
  '--un-gradient-from',
  '--un-gradient-to',
  '--un-gradient-via',
])

const extractCssVarOpacityPct = (selector: string): number | null => {
  const m = selector.match(/\\\/(?:\\\[(\d*(?:\\\.\d+)?)(?:\\(%))?\\\]|(\d+(?:\\\.\d+)?))(?=$|[:\s,>+~\[])/)
  if (!m) return null
  if (m[3] !== undefined) {
    const pct = Number(m[3].replace(/\\\./g, '.'))
    return Number.isFinite(pct) && pct >= 0 && pct <= 100 ? pct : null
  }
  const num = Number(m[1].replace(/\\\./g, '.'))
  if (!Number.isFinite(num) || num < 0) return null
  if (m[2] === '%') return num <= 100 ? num : null
  return num <= 1 ? Number((num * 100).toFixed(4)) : (num <= 100 ? num : null)
}

const cssVarOpacity: Postprocessor = (util) => {
  const pct = extractCssVarOpacityPct(util.selector)
  if (pct === null) return
  for (const entry of util.entries) {
    if (!CSS_VAR_COLOR_PROPS.has(entry[0]) || typeof entry[1] !== 'string') continue
    const raw = entry[1].trim()
    const importantMatch = raw.match(/\s*!important$/)
    const important = importantMatch ? ' !important' : ''
    const val = importantMatch ? raw.slice(0, importantMatch.index).trim() : raw
    const varMatch = val.match(/^(var\(--(?:[^()]|\([^()]*\))+\))(\s+var\(--un-gradient-[^)]+\))?$/)
    if (varMatch) {
      const suffix = varMatch[2] ?? ''
      entry[1] = `color-mix(in srgb, ${varMatch[1]} ${pct}%, transparent)${suffix}${important}`
    }
  }
}

// 管理端间距工具类统一跟随布局大小: 组件尺寸负责 EP 控件, 这里负责页面 p-/m-/gap-/rounded- 布局.
const adminDensityUtilities: Postprocessor = (util) => {
  if (util.selector.includes('::')) return
  const spacing: CSSEntries = []
  const margins: CSSEntries = []
  const radii: CSSEntries = []
  for (const [property, rawValue] of util.entries) {
    const rawText = String(rawValue)
    const match = rawText.match(/^(-?\d*\.?\d+)(px|rem)(\s*!important)?$/)
    if (!match || Number(match[1]) === 0) continue
    const value = `${match[1]}${match[2]}`
    const important = match[3] ?? ''
    if (/^(padding(?:-(?:top|right|bottom|left))?|gap|row-gap|column-gap)$/.test(property)) {
      spacing.push([property, `calc(${value} * var(--admin-density-scale, 1))${important}`])
    } else if (/^margin(?:-(?:top|right|bottom|left))?$/.test(property)) {
      margins.push([property, `calc(${value} * var(--admin-density-scale, 1))${important}`])
    } else if (/^border(?:-(?:top-left|top-right|bottom-left|bottom-right))?-radius$/.test(property)) {
      radii.push([property, `calc(${value} * var(--admin-density-scale, 1))${important}`])
    }
  }
  if (!spacing.length && !margins.length && !radii.length) return
  const selector = `:where(html[data-admin-theme]) :is(${util.selector})`
  const densityRule = { ...util, sort: (util.sort ?? 0) + 0.03, noMerge: true }
  return [
    util,
    ...(spacing.length ? [{ ...densityRule, selector, entries: spacing }] : []),
    ...(margins.length
      ? [{ ...densityRule, selector: `${selector}:where(:not(.fixed):not(.absolute):not([data-admin-fixed-spacing]))`, entries: margins }]
      : []),
    ...(radii.length ? [{ ...densityRule, selector, entries: radii }] : []),
  ]
}

const clientDisplayUtilities: Postprocessor = (util) => {
  if (util.selector.includes('::')) return
  const typographyAndSpacing: CSSEntries = []
  const padding: CSSEntries = []
  const margins: CSSEntries = []
  const controlSizes: CSSEntries = []
  for (const [property, rawValue] of util.entries) {
    // space-x/space-y 的间距藏在 calc 中, 保留 Uno 的正反方向计算.
    const rawText = String(rawValue)
    if (property === 'font-size' && rawText.startsWith('var(')) {
      const match = util.selector.match(/text-(xs|sm|base|lg|xl)(?:$|[:\s])/)
      const sizes: Record<string, number> = { xs: 12, sm: 14, base: 16, lg: 18, xl: 20 }
      if (match) typographyAndSpacing.push([property, `max(0px, calc(${sizes[match[1]]}px + var(--client-font-offset, 0px)))`])
      continue
    }
    if (property === '--un-shadow' && /-?\d*\.?\d+(?:px|rem)/.test(rawText)) {
      typographyAndSpacing.push([property, rawText.replace(/-?\d*\.?\d+(?:px|rem)/g, (length) => `calc(${length} * var(--client-shadow-scale, 1))`)])
      continue
    }
    if (property.startsWith('margin') && rawText.includes('--un-space-') && rawText.startsWith('calc(')) {
      const important = /\s*!important$/.test(rawText) ? ' !important' : ''
      const expression = rawText.replace(/\s*!important$/, '')
      margins.push([property, `calc(${expression} * var(--client-spacing-scale, 1))${important}`])
      continue
    }
    const match = rawText.match(/^(-?\d*\.?\d+)(px|rem)(\s*!important)?$/)
    if (!match || Number(match[1]) === 0) continue
    const value = `${match[1]}${match[2]}`
    const important = match[3] ?? ''
    if (property === 'font-size') {
      typographyAndSpacing.push([property, `max(0px, calc(${value} + var(--client-font-offset, 0px)))${important}`])
    } else if (/^(padding(?:-(?:top|right|bottom|left))?|gap|row-gap|column-gap)$/.test(property)) {
      if (property.startsWith('padding')) {
        padding.push([property, `calc(${value} * var(--client-spacing-scale, 1))${important}`])
        controlSizes.push([property, `max(0px, calc(${value} + var(--client-spacing-offset, 0px)))${important}`])
      } else {
        typographyAndSpacing.push([property, `calc(${value} * var(--client-spacing-scale, 1))${important}`])
      }
    } else if (/^margin(?:-(?:top|right|bottom|left))?$/.test(property)) {
      margins.push([property, `calc(${value} * var(--client-spacing-scale, 1))${important}`])
    } else if (/^border(?:-(?:top-left|top-right|bottom-left|bottom-right))?-radius$/.test(property)) {
      typographyAndSpacing.push([property, `calc(${value} * var(--client-radius-scale, 1))${important}`])
    } else if (/^border(?:-(?:top|right|bottom|left))?-width$/.test(property)) {
      typographyAndSpacing.push([property, `calc(${value} * var(--client-border-scale, 1))${important}`])
    } else if (property === 'height' || property === 'width') {
      controlSizes.push([property, `max(min(${value}, 24px), calc(${value} + var(--client-control-size-offset, 0px)))${important}`])
    }
  }
  const selector = `:where(html[data-client-theme]) :is(${util.selector})`
  // Uno 会按 sort 再按选择器排序, 必须显式让覆盖项位于原规则之后.
  const clientRule = { ...util, sort: (util.sort ?? 0) + 0.01, noMerge: true }
  return [
    util,
    ...(typographyAndSpacing.length ? [{ ...clientRule, selector, entries: typographyAndSpacing }] : []),
    ...(padding.length ? [{ ...clientRule, selector: `${selector}:where(:not([data-client-fixed-spacing]))`, entries: padding }] : []),
    // 固定导航的占位留白和浮层定位间距由各自布局负责.
    ...(margins.length ? [{ ...clientRule, selector: `${selector}:where(:not(.absolute):not(.fixed):not([data-client-fixed-spacing]))`, entries: margins }] : []),
    ...(controlSizes.length ? [{
      ...clientRule,
      sort: (util.sort ?? 0) + 0.02,
      selector: `${selector}:where(button, a, input:not([type='checkbox']):not([type='radio']), select, textarea, [role='button'], [role='tab'], .t-btn, .t-btn-active, .t-btn-primary, .t-btn-danger):where(:not(.glass-card):not(.t-card):not(.home-card))`,
      entries: controlSizes,
    }] : []),
  ]
}

// 正文、标题及响应式字号跟随后台基准字号,不改变 rem 布局或组件尺寸.
const adminTypographyUtilities: Postprocessor = (util) => {
  if (util.selector.includes('::')) return
  const entries: CSSEntries = []
  for (const [property, value] of util.entries) {
    if (property !== 'font-size') continue
    const match = String(value).match(/^([\d.]+(?:px|rem))(\s*!important)?$/)
    if (match) entries.push([property, `calc(${match[1]} + var(--admin-font-reference) - 14px)${match[2] ?? ''}`])
  }
  if (!entries.length) return
  return [util, { ...util, selector: `html[data-admin-theme] :is(${util.selector})`, entries, sort: (util.sort ?? 0) + 0.01, noMerge: true }]
}

export default defineConfig({
  postprocess: (util) => {
    cssVarOpacity(util)
    const admin = adminDensityUtilities(util)
    const client = clientDisplayUtilities(util)
    const typography = adminTypographyUtilities(util)
    return [...(Array.isArray(admin) ? admin : [util]), ...(Array.isArray(client) ? client.slice(1) : []), ...(Array.isArray(typography) ? typography.slice(1) : [])]
  },
  presets: [
    // 原 tailwind.config.js 设了 corePlugins.preflight=false(无 reset), 迁移保持一致: 关闭 unocss preflight
    presetUno({ dark: 'class', preflight: false }),
    presetIcons({
      scale: 1.2,
      warn: true,
      extraProperties: {
        display: 'inline-block',
        'vertical-align': 'middle',
      },
    }),
    presetTypography(),
  ],
  transformers: [transformerDirectives(), transformerVariantGroup()],
  theme: {
    fontFamily: { sans: 'var(--t-font-family)', mono: 'var(--t-font-mono, monospace)' },
    fontSize: {
      xs: 'var(--el-font-size-extra-small)',
      sm: 'var(--admin-font-fixed-base)',
      base: 'var(--admin-font-base)',
      lg: 'var(--el-font-size-medium)',
      xl: 'var(--el-font-size-large)',
    },
    // 对齐原 tailwind.config.js 的 screens, 保持现有响应式断点不变
    breakpoints: {
      sm: '640px',
      md: '768px',
      lg: '1024px',
      xl: '1280px',
      '2xl': '1536px',
      '3xl': '1920px',
    },
    // 主题 token 颜色: 让 bg-t-surface / text-t / text-t-secondary 等类跟随主题与暗色
    colors: {
      t: {
        page: 'var(--t-bg-page)',
        surface: 'var(--t-bg-surface)',
        'surface-alt': 'var(--t-bg-surface-alt)',
        hover: 'var(--t-bg-hover)',
        active: 'var(--t-bg-active)',
        primary: 'var(--t-color-primary)',
        'primary-hover': 'var(--t-color-primary-hover)',
        'primary-light': 'var(--t-color-primary-light)',
        success: 'var(--t-color-success)',
        warning: 'var(--t-color-warning)',
        danger: 'var(--t-color-danger)',
        info: 'var(--t-color-info)',
      },
    },
    // 注意: border-t 在 UnoCSS 是 border-top-width, 边框颜色用 border-[var(--t-border)] 显式写法
    textColor: {
      t: {
        DEFAULT: 'var(--t-text-primary)',
        secondary: 'var(--t-text-secondary)',
        muted: 'var(--t-text-muted)',
        disabled: 'var(--t-text-disabled)',
      },
    },
  },
  rules: [
    // 控件宽度随「组件尺寸」档位等比缩放 —— 与 w-N 同一刻度(1 单位 = 0.25rem = 4px), 仅多乘一个缩放系数
    // 为什么需要: Element Plus 换档不只变高, 横向 padding(select 16→24→32px)与字号(12→14px)一起长,
    // 硬上限 w-N 在 default/large 档会截断占位符与选项文本。系数与推导见 tokens/_base.scss 的 --admin-field-scale
    // 用在会随档位变形的交互控件上(el-input/el-select/el-input-number/el-date-picker 等), 纯展示容器仍用 w-N
    [/^field-w-(\d+)$/, ([, n]) => ({ '--admin-field-w': `calc(${Number(n) * 0.25}rem * var(--admin-field-scale))`, width: `calc(${Number(n) * 0.25}rem * var(--admin-field-scale))` })],
    // 任意值形态: field-w-[200px] / field-w-[18.8rem] —— 单位不限死(px/rem/em/ch 都收),
    // 否则现场写了 rem 会静默不生成类, 宽度直接丢失
    [/^field-w-\[([^\]]+)\]$/, ([, v]) => ({ '--admin-field-w': `calc(${v} * var(--admin-field-scale))`, width: `calc(${v} * var(--admin-field-scale))` })],
  ],
  // 模板/JS 里的静态图标 class(lucide / tabler 系列)由 unocss 自动提取
  // 后端动态菜单图标走 @iconify/vue <Icon> 运行时渲染, 无需 safelist
  // 仅当出现运行时拼接的 class(模板字符串)时才需在此声明
  safelist: [
    // dashboard.vue 的 JS 计算属性(runtimeItems/mysqlItems/redisItems)动态返回的颜色类
    'text-t', 'text-t-secondary', 'text-t-muted',
    'text-blue-400', 'text-blue-500', 'text-cyan-400', 'text-green-500',
    'text-indigo-400', 'text-orange-400', 'text-orange-500', 'text-purple-400',
    'text-red-400', 'text-red-500', 'text-teal-400',
  ],
})

const option = (value, label, key = value) => ({ value, label, labelKey: `t_display_value_${key}` })

export const DISPLAY_FIELDS = Object.freeze([
  {
    key: 'contrast',
    label: '对比度',
    group: 'appearance',
    default: 'standard',
    options: [option('standard', '标准'), option('enhanced', '增强'), option('system', '跟随系统')],
  },
  {
    key: 'transparency',
    label: '透明度',
    group: 'appearance',
    default: 'theme',
    options: [
      option('theme', '跟随主题'),
      option('reduced', '降低透明度'),
      option('solid', '实色'),
      option('system', '跟随系统'),
    ],
  },
  {
    key: 'motion',
    label: '动效',
    group: 'appearance',
    default: 'system',
    options: [option('system', '跟随系统'), option('reduced', '减少动效', 'motion_reduced')],
  },
  {
    key: 'fontFamily',
    label: '界面字体',
    group: 'text',
    default: 'theme',
    options: [
      option('theme', '跟随主题 (中英圆润)'),
      option('rounded', '圆润 · 圆体简 (Nunito)', 'font_rounded'),
      option('gensen_rounded', '圆润 · 源泉圆体 (Nunito)', 'font_gensen_rounded'),
      option('quicksand', '圆润 · Quicksand', 'font_quicksand'),
      option('varela_round', '圆润 · Varela Round', 'font_varela_round'),
      option('maple_mono', '圆角等宽 (Maple Mono)', 'font_maple_mono'),
      option('inter', '现代无衬线 (Inter)'),
      option('jetbrains_mono', '等宽 (JetBrains Mono)', 'font_jetbrains_mono'),
      option('system', '系统字体', 'font_system'),
    ],
  },
  {
    key: 'codeFont',
    label: '代码字体',
    group: 'text',
    default: 'maple_mono',
    options: [option('maple_mono', 'Maple Mono', 'font_maple_mono'), option('jetbrains_mono', 'JetBrains Mono', 'font_jetbrains_mono'), option('varela_round', 'Varela Round', 'font_varela_round'), option('quicksand', 'Quicksand', 'font_quicksand'), option('rounded', '圆润 (Nunito)', 'font_rounded'), option('theme', '跟随主题'), option('system', '系统等宽', 'mono_system'), option('consolas', 'Consolas')],
  },
  {
    key: 'fontWeight',
    label: '字重',
    group: 'text',
    default: '600',
    options: [
      option('theme', '跟随主题'),
      option('300', '偏细 (300)', 'weight_light'),
      option('400', '普通 (400)', 'weight_regular'),
      option('500', '中等 (500)', 'weight_medium'),
      option('600', '偏粗 (600)', 'weight_semibold'),
      option('700', '粗体 (700)', 'weight_bold'),
    ],
  },
  {
    key: 'textShadow',
    label: '文字阴影',
    group: 'text',
    default: 'theme',
    options: [option('theme', '跟随主题'), option('off', '关闭')],
  },
  {
    key: 'interaction',
    label: '文字操作',
    group: 'interaction',
    default: 'copy',
    options: [option('copy', '点击复制'), option('select', '选择优先')],
  },
  {
    key: 'selection',
    label: '选区高亮',
    group: 'interaction',
    default: 'theme',
    options: [option('theme', '跟随主题'), option('strong', '强化高亮')],
  },
  {
    key: 'tableStyle',
    label: '表格样式',
    group: 'reading',
    default: 'theme',
    options: [option('theme', '跟随主题'), option('striped', '斑马纹'), option('grid', '加强分隔线')],
  },
  {
    key: 'tableHover',
    label: '表格行高亮',
    group: 'reading',
    default: 'theme',
    options: [option('theme', '跟随主题'), option('strong', '强化高亮')],
  },
  {
    key: 'lineHeight',
    label: '正文行距',
    group: 'reading',
    default: 'theme',
    options: [
      option('theme', '跟随页面'),
      option('1.6', '标准 (1.6)', 'line_standard'),
      option('1.8', '宽松 (1.8)', 'line_relaxed'),
      option('2', '更宽松 (2.0)', 'line_spacious'),
    ],
  },
  {
    key: 'readingWidth',
    label: '阅读宽度',
    group: 'reading',
    default: 'theme',
    options: [option('theme', '跟随页面'), option('comfortable', '舒适阅读'), option('wide', '宽屏')],
  },
  {
    key: 'codeWrap',
    label: '代码与日志换行',
    group: 'reading',
    default: 'theme',
    options: [option('theme', '跟随页面'), option('wrap', '自动换行'), option('scroll', '横向滚动')],
  },
])

export const DISPLAY_DEFAULTS = Object.freeze(
  Object.fromEntries(DISPLAY_FIELDS.map((field) => [field.key, field.default])),
)
export const DISPLAY_GROUPS = Object.freeze([
  { key: 'appearance', label: '外观' },
  { key: 'text', label: '文字' },
  { key: 'interaction', label: '选择与复制' },
  { key: 'reading', label: '表格与阅读' },
])
export const COLOR_MODE_OPTIONS = Object.freeze([
  option('auto', '跟随系统', 'system'),
  option('light', '浅色'),
  option('dark', '深色'),
])
const roundedCjkStack = "'Yuanti SC', '圆体-简', 'STYuanti-SC', 'GenSenRounded2 TW', 'GenSenRounded2 JP', 'HarmonyOS Sans SC', 'PingFang SC', 'YouYuan', 'Microsoft YaHei', sans-serif"
const gensenCjkStack = "'GenSenRounded2 TW', 'GenSenRounded2 JP', 'Yuanti SC', '圆体-简', 'HarmonyOS Sans SC', 'PingFang SC', 'YouYuan', 'Microsoft YaHei', sans-serif"
const roundedFontFamily = `'Nunito', ${roundedCjkStack}`
const gensenRoundedFontFamily = `'Nunito', ${gensenCjkStack}`
const mapleFontFamily = `'Maple Mono', ${roundedCjkStack}`
const jetbrainsFontFamily = "'JetBrains Mono', 'Microsoft YaHei', monospace"
const varelaFontFamily = `'Varela Round', ${roundedCjkStack}`
const quicksandFontFamily = `'Quicksand', ${roundedCjkStack}`
export const DISPLAY_FONT_FAMILIES = Object.freeze({
  system: "-apple-system, BlinkMacSystemFont, 'Segoe UI', 'Microsoft YaHei', sans-serif",
  inter: "'Inter', -apple-system, BlinkMacSystemFont, 'Segoe UI', 'Microsoft YaHei', sans-serif",
  rounded: roundedFontFamily,
  gensen_rounded: gensenRoundedFontFamily,
  maple_mono: mapleFontFamily,
  jetbrains_mono: jetbrainsFontFamily,
  varela_round: varelaFontFamily,
  quicksand: quicksandFontFamily,
})
export const DISPLAY_CODE_FONTS = Object.freeze({
  maple_mono: mapleFontFamily,
  jetbrains_mono: jetbrainsFontFamily,
  varela_round: varelaFontFamily,
  quicksand: quicksandFontFamily,
  rounded: roundedFontFamily,
  system: 'ui-monospace, monospace',
  consolas: "Consolas, 'Liberation Mono', monospace",
})

export const normalizeDisplayPreferences = (raw, defaults = DISPLAY_DEFAULTS) =>
  Object.fromEntries(
    DISPLAY_FIELDS.map((field) => [
      field.key,
      field.options.some((item) => item.value === raw?.[field.key]) ? raw[field.key] : defaults[field.key],
    ]),
  )

export const hasTextSelection = (element) => {
  const selection = element.ownerDocument.getSelection()
  return (
    !!selection &&
    !selection.isCollapsed &&
    (element.contains(selection.anchorNode) || element.contains(selection.focusNode))
  )
}

export const getEditorDisplayOptions = (preferences, dark, enhanced) => ({
  theme: enhanced ? (dark ? 'hc-black' : 'hc-light') : dark ? 'vs-dark' : 'vs',
  wordWrap: preferences.codeWrap === 'scroll' ? 'off' : 'on',
  fontFamily:
    DISPLAY_CODE_FONTS[preferences.codeFont === 'theme' ? DISPLAY_DEFAULTS.codeFont : preferences.codeFont],
  fontWeight: preferences.fontWeight === 'theme' ? DISPLAY_DEFAULTS.fontWeight : preferences.fontWeight,
})

export const getDisplayPalette = (dark) =>
  dark
    ? {
        page: '#0b1220',
        surface: '#111827',
        subtle: '#1f2937',
        primary: '#f9fafb',
        secondary: '#e2e8f0',
        muted: '#cbd5e1',
        border: '#94a3b8',
        hover: '#293d5c',
        stripe: '#192337',
        selected: '#334a70',
        accent: '#93c5fd',
        accentText: '#111827',
        selection: '#93c5fd',
        selectionText: '#111827',
        green: '#86efac',
        red: '#fca5a5',
        amber: '#fde68a',
        blue: '#93c5fd',
        purple: '#d8b4fe',
        pink: '#f9a8d4',
        cyan: '#67e8f9',
        teal: '#5eead4',
      }
    : {
        page: '#f1f5f9',
        surface: '#ffffff',
        subtle: '#f1f5f9',
        primary: '#111827',
        secondary: '#334155',
        muted: '#475569',
        border: '#64748b',
        hover: '#dbeafe',
        stripe: '#f1f5f9',
        selected: '#bfdbfe',
        accent: '#1d4ed8',
        accentText: '#ffffff',
        selection: '#1d4ed8',
        selectionText: '#ffffff',
        green: '#166534',
        red: '#991b1b',
        amber: '#92400e',
        blue: '#1e40af',
        purple: '#6b21a8',
        pink: '#9d174d',
        cyan: '#155e75',
        teal: '#115e59',
      }

import { defineConfig, presetUno, presetIcons, presetTypography, transformerDirectives, transformerVariantGroup } from 'unocss'

export default defineConfig({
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
    [/^field-w-(\d+)$/, ([, n]) => ({ width: `calc(${Number(n) * 0.25}rem * var(--admin-field-scale))` })],
    // 任意值形态: field-w-[200px] / field-w-[18.8rem] —— 单位不限死(px/rem/em/ch 都收),
    // 否则现场写了 rem 会静默不生成类, 宽度直接丢失
    [/^field-w-\[([^\]]+)\]$/, ([, v]) => ({ width: `calc(${v} * var(--admin-field-scale))` })],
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

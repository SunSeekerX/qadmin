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

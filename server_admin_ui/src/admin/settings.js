import { env } from '@/shared/libs/env.js'
import { DEFAULT_ADMIN_FONT_FAMILY } from '@/admin/libs/font_settings.js'

// [人工决策-2026-09-26 14:45:06] 标签栏位置三档合一: 关闭 / 面包屑右侧(默认) / 独立一行，自 llysc 同步
export const TAGS_VIEW_MODE_OPTIONS = Object.freeze([
  { label: '关闭', value: 'off' },
  { label: '面包屑右侧', value: 'inline' },
  { label: '独立一行', value: 'row' },
])

export const MENU_ITEM_HEIGHT = Object.freeze({
  default: 38,
  min: 28,
  presets: [{ label: '紧凑', value: 34 }, { label: '标准', value: 38 }, { label: '宽松', value: 42 }],
})

export const normalizeMenuItemHeight = (value) =>
  Number.isFinite(value) && value >= MENU_ITEM_HEIGHT.min ? Math.round(value) : MENU_ITEM_HEIGHT.default

export default {
  menuItemHeight: MENU_ITEM_HEIGHT.default,
  /**
   * 网页标题
   */
  title: env.siteName,
  /**
   * 主题预设
   */
  dataTheme: 'eye_care',
  /**
   * 侧边栏主题 深色主题theme-dark，浅色主题theme-light
   */
  sideTheme: 'theme-dark',
  /**
   * 是否系统布局配置
   */
  showSettings: true,

  /**
   * 是否显示顶部导航
   */
  topNav: false,

  /**
   * tagsView 位置: off 关闭 / inline 面包屑右侧 / row navbar 下方独立一行
   */
  tagsViewMode: 'inline',

  /**
   * 后台字体家族
   */
  fontFamily: DEFAULT_ADMIN_FONT_FAMILY,

  /**
   * 是否固定头部
   */
  fixedHeader: true,

  /**
   * 是否显示logo
   */
  sidebarLogo: true,

  /**
   * 是否显示动态标题
   */
  dynamicTitle: true,

  /**
   * 菜单手风琴模式（同一时间只展开一个子菜单）
   */
  menuUniqueOpened: false,

  /**
   * 默认展开全部菜单
   */
  menuExpandAll: true,

  /**
   * @type {string | array} 'production' | ['production', 'development']
   * @description Need show err logs component.
   * The default is only used in the production env
   * If you want to also use it in dev, you can pass ['production', 'development']
   */
  errorLog: 'production',
}

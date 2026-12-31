// 主题引导: 在 createApp().mount 之前同步落地主题色阶, 消除刷新时的主题闪烁
// (App.vue 的 onMounted+nextTick 套用偏晚, 非默认主题首屏会先闪 EP 默认色)
// 必须作为 main.js 的第一个 import, 早于 element-plus
import { applyTheme } from '@/admin/libs/theme_tokens.js'
import { ADMIN_LAYOUT_DEFAULTS } from '@/admin/libs/display_defaults.js'
import { applyAdminFontSettings, DEFAULT_ADMIN_BASE_FONT_SIZE } from '@/admin/libs/font_settings.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'

// admin-only 应用, index.html 静态带 data-admin-theme, 无需判断公共页
// 暗色取 vueuse useDark(storageKey='admin-dark-mode')落盘的原始值, 与 dark_mode.js 一致
const colorMode = localStorage.getItem('admin-dark-mode') ?? ADMIN_LAYOUT_DEFAULTS.colorMode
const isDark = colorMode === 'dark' || (colorMode === 'auto' && window.matchMedia('(prefers-color-scheme: dark)').matches)

const setting = storage.get(SysKeys.layoutSetting, {})
const savedPrefs = storage.get(SysKeys.displayPreferences, {})
applyTheme(setting.dataTheme || 'eye_care', isDark, {
  brightness: storage.get(SysKeys.themeBrightness),
  contrastLevel: storage.get(SysKeys.themeContrast),
  contrastEnhanced: savedPrefs?.contrast === 'enhanced',
})
applyAdminFontSettings(setting.fontFamily, storage.get(SysKeys.baseFontSize, DEFAULT_ADMIN_BASE_FONT_SIZE))
const size = storage.get(SysKeys.size, ADMIN_LAYOUT_DEFAULTS.size)
if (['small', 'default', 'large'].includes(size)) document.documentElement.setAttribute('data-admin-size', size)

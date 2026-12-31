import { DISPLAY_FIELDS } from '../../shared/libs/display_preferences.js'

// 生成后台「布局设置」完整快照(主题预设 + 显示/阅读偏好 + 全部布局开关), 供一键复制给开发/同步默认配置
export const buildAdminLayoutSettingsSnapshot = ({ settings, app, colorMode, preferences, brightness, contrastLevel }) => {
  const dataTheme = settings.dataTheme
  const menuExpandAll = Boolean(settings.menuExpandAll)
  const displayPreferences = Object.fromEntries(DISPLAY_FIELDS.map((field) => [field.key, preferences[field.key]]))
  if (settings.fontFamily !== undefined) displayPreferences.fontFamily = settings.fontFamily

  return {
    dataTheme,
    colorMode,
    ...(brightness !== undefined ? { brightness } : {}),
    ...(contrastLevel !== undefined ? { contrastLevel } : {}),
    baseFontSize: app.baseFontSize,
    size: app.size,
    ...displayPreferences,
    menuItemHeight: settings.menuItemHeight,
    topNav: Boolean(settings.topNav),
    tagsViewMode: settings.tagsViewMode,
    fixedHeader: Boolean(settings.fixedHeader),
    sidebarLogo: Boolean(settings.sidebarLogo),
    dynamicTitle: Boolean(settings.dynamicTitle),
    menuUniqueOpened: menuExpandAll ? false : Boolean(settings.menuUniqueOpened),
    menuExpandAll,
  }
}

export const formatAdminLayoutSettingsSnapshot = (params) =>
  JSON.stringify(buildAdminLayoutSettingsSnapshot(params), null, 2)

import store from '@/admin/store/index.js'
import defaultSettings from '@/admin/settings.js'
import useSettingsStore from '@/admin/store/modules/settings.js'

/**
 * 动态修改标题
 */
export function useDynamicTitle() {
  const settingsStore = useSettingsStore()
  if (settingsStore.dynamicTitle) {
    document.title = settingsStore.title + ' - ' + defaultSettings.title
  } else {
    document.title = defaultSettings.title
  }
}

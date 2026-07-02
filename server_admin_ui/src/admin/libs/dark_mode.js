import { useDark, useToggle } from '@vueuse/core'
import { watch } from 'vue'

import useSettingsStore from '@/admin/store/modules/settings.js'
import { applyTheme } from '@/admin/libs/theme_tokens.js'

// onChanged 接管 dark class 切换，public 页面不添加 dark class
export const isDark = useDark({
  storageKey: 'admin-dark-mode',
  onChanged(dark, defaultHandler) {
    if (document.documentElement.hasAttribute('data-admin-theme')) {
      defaultHandler(dark ? 'dark' : 'light')
    }
  },
})

watch(isDark, (dark) => {
  if (!document.documentElement.hasAttribute('data-admin-theme')) return
  applyTheme(useSettingsStore().dataTheme, dark)
})

export const toggleDark = useToggle(isDark)

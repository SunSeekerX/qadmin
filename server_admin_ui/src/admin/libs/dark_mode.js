import { computed, watch } from 'vue'
import { useStorage, useToggle } from '@vueuse/core'

import useSettingsStore from '@/admin/store/modules/settings.js'
import { applyTheme } from '@/admin/libs/theme_tokens.js'
import { useAdminDisplay } from '@/admin/libs/display.js'
import { ADMIN_LAYOUT_DEFAULTS } from '@/admin/libs/display_defaults.js'
import { beginThemeChange } from '@/shared/libs/theme_transition.js'

export const colorMode = useStorage('admin-dark-mode', ADMIN_LAYOUT_DEFAULTS.colorMode)
if (!['auto', 'light', 'dark'].includes(colorMode.value)) colorMode.value = ADMIN_LAYOUT_DEFAULTS.colorMode
const display = useAdminDisplay()
const { systemDark } = display
export const isDark = computed({
  get: () => colorMode.value === 'auto' ? systemDark.value : colorMode.value === 'dark',
  set: (value) => { colorMode.value = value ? 'dark' : 'light' },
})
watch(isDark, (dark) => {
  if (!document.documentElement.hasAttribute('data-admin-theme')) return
  beginThemeChange()
  document.documentElement.classList.toggle('dark', dark)
}, { immediate: true })
watch(isDark, (dark) => {
  if (document.documentElement.hasAttribute('data-admin-theme')) {
    applyTheme(useSettingsStore().dataTheme, dark, {
      brightness: display.brightness.value,
      contrastLevel: display.contrastLevel.value,
      contrastEnhanced: display.contrastEnhanced.value,
    })
  }
})
export const toggleDark = useToggle(isDark)

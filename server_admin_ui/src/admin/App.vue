<script setup>
import { getToken } from '@/admin/libs/auth.js'
import { sessionHeartbeat } from '@/admin/libs/http_api.js'
import { startSessionKeepalive } from '@/admin/libs/session_keepalive.js'
import useAppStore from '@/admin/store/modules/app.js'
import useSettingsStore from '@/admin/store/modules/settings.js'
import { isDark } from '@/admin/libs/dark_mode.js'
import { applyTheme } from '@/admin/libs/theme_tokens.js'
import { applyAdminFontSettings } from '@/admin/libs/font_settings.js'
import { useAdminDisplay } from '@/admin/libs/display.js'
import { useDisplayRoot } from '@/shared/libs/use_display_preferences.js'
import VersionBadge from '@/admin/components/VersionBadge/index.vue'

// 组件尺寸的 Element Plus 侧收口在 main.js(app.use 传 computed), 覆盖组件树 + 函数式服务;
// 这里只负责 CSS 侧: 把挡位写到 html 属性上驱动控件宽度缩放
const appStore = useAppStore()
const settingsStore = useSettingsStore()
const adminDisplay = useAdminDisplay()
useDisplayRoot('admin', adminDisplay, isDark)
watch(
  [
    () => settingsStore.dataTheme,
    isDark,
    adminDisplay.brightness,
    adminDisplay.contrastLevel,
    adminDisplay.contrastEnhanced,
    adminDisplay.transparency,
  ],
  ([themeName, dark, brightness, contrastLevel, contrastEnhanced]) => {
    if (!document.documentElement.hasAttribute('data-admin-theme')) return
    applyTheme(themeName, dark, { brightness, contrastLevel, contrastEnhanced })
  },
  { immediate: true, flush: 'post' },
)
watch(
  () => settingsStore.menuItemHeight,
  (height) => document.documentElement.style.setProperty('--admin-menu-item-height', `${height}px`),
  { immediate: true },
)

// 档位同时驱动 CSS 侧的控件宽度缩放(html[data-admin-size] → --admin-field-scale → field-w-N)
// 换档时 EP 的横向 padding 与字号一起长, 宽度不跟着放大会截断文本; 推导见 tokens/_base.scss
// 写 html 而非 #app: 弹层 teleport 到 body 外, 挂在 #app 上变量取不到
watch(() => appStore.size, (size) => document.documentElement.setAttribute('data-admin-size', size), { immediate: true })
watch(
  [() => appStore.baseFontSize, () => settingsStore.fontFamily],
  ([baseFontSize, fontFamily]) => applyAdminFontSettings(fontFamily, baseFontSize),
  { immediate: true },
)

let stopKeepalive
onMounted(() => {
  stopKeepalive = startSessionKeepalive(getToken, sessionHeartbeat)
  nextTick(() => {
    if (document.documentElement.hasAttribute('data-admin-theme')) {
      applyTheme(settingsStore.dataTheme, isDark.value, {
        brightness: adminDisplay.brightness.value,
        contrastLevel: adminDisplay.contrastLevel.value,
        contrastEnhanced: adminDisplay.contrastEnhanced.value,
      })
    }
  })
})

onUnmounted(() => stopKeepalive?.())
</script>

<template>
  <router-view />
  <version-badge />
</template>

<style lang="scss">
@import url('@/admin/assets/fonts/inter/inter_local.css');

/* 全局字体 - 由 token 驱动，仅管理系统页面生效 */
html[data-admin-theme] {
  font-family: var(--t-font-family) !important;
  font-weight: var(--display-font-weight, 500) !important;
  letter-spacing: var(--t-letter-spacing);
  -webkit-font-smoothing: antialiased;
  -moz-osx-font-smoothing: grayscale;
}

html[data-admin-theme] body,
html[data-admin-theme] #app {
  font-family: var(--t-font-family);
  font-weight: var(--display-font-weight, 500);
}

// 默认字重保持 500, 但把规则降为零优先级, 让 font-bold/font-semibold 以及组件自身字重生效; 护眼冷雾跟随主题原生字重层级
:where(html[data-admin-theme]:not([data-theme='eye_care'][data-display-font-weight='theme']) *) {
  font-family: inherit;
  font-weight: var(--display-font-weight, 500);
  font-feature-settings: 'tnum';
  text-shadow: var(--admin-text-shadow);
  box-sizing: border-box;
}
:where(html[data-admin-theme][data-theme='eye_care'][data-display-font-weight='theme'] *) {
  font-family: inherit;
  font-feature-settings: 'tnum';
  text-shadow: var(--admin-text-shadow);
  box-sizing: border-box;
}

/* 金额显示专用样式 */
html[data-admin-theme] .amount {
  font-weight: var(--t-font-weight-medium);
  font-feature-settings: 'tnum';
}
*,
*::before,
*::after {
  box-sizing: border-box;
}
</style>

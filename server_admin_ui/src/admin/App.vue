<script setup>
import useSettingsStore from '@/admin/store/modules/settings.js'
import { isDark } from '@/admin/libs/dark_mode.js'
import { applyTheme } from '@/admin/libs/theme_tokens.js'
import VersionBadge from '@/admin/components/VersionBadge/index.vue'

onMounted(() => {
  nextTick(() => {
    if (document.documentElement.hasAttribute('data-admin-theme')) {
      applyTheme(useSettingsStore().dataTheme, isDark.value)
    }
  })
})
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
  font-weight: 500 !important;
  letter-spacing: var(--t-letter-spacing);
  -webkit-font-smoothing: antialiased;
  -moz-osx-font-smoothing: grayscale;
}

html[data-admin-theme] body,
html[data-admin-theme] #app {
  font-family: var(--t-font-family);
  font-weight: 500;
}

html[data-admin-theme] * {
  font-family: var(--t-font-family);
  font-weight: 500;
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

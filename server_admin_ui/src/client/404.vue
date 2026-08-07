<template>
  <div class="min-h-screen flex flex-col items-center justify-center gap-4 px-4 transition-all duration-300" :style="[bgStyle, cssVars]">
    <BgLayer />
    <FloatingControlDock
      :themes="themes" :current-theme="currentTheme" :glass-bg="theme.glassBg" :glass-border="theme.glassBorder"
      :text-color="theme.textPrimary" :is-dark="isDark" :is-light-bg="isLightBg" :primary-color="theme.primary" :secondary-color="theme.secondary"
      show-backend @set-theme="setTheme" @toggle-dark="toggleDark"
    />

    <h1 class="text-7xl font-bold t-text">404</h1>
    <p class="text-base t-text-secondary">{{ t('t_404_title') }}</p>
    <p class="text-sm t-text-muted">{{ t('t_404_desc') }}</p>
    <div class="flex items-center gap-3 mt-2">
      <router-link to="/" class="t-btn px-4 py-2 rounded-xl text-sm t-text">{{ t('t_back_home') }}</router-link>
      <!-- 后台是独立入口(非本 SPA 路由)，必须用原生 a 触发整页跳转 -->
      <a href="/admin/dashboard" class="t-btn px-4 py-2 rounded-xl text-sm t-text">{{ t('t_go_admin') }}</a>
    </div>
  </div>
</template>

<script setup>
import { useI18n } from 'vue-i18n'

import { useTheme } from '@/client/theme/index.js'
import BgLayer from '@/client/components/bg_layer.vue'
import FloatingControlDock from '@/client/components/floating_control_dock.vue'

const { t } = useI18n()
const { themes, currentTheme, isDark, isLightBg, theme, cssVars, bgStyle, setTheme, toggleDark } = useTheme()
</script>

<template>
  <div class="min-h-screen overflow-hidden flex flex-col items-center justify-center px-4 transition-all duration-300" :style="[bgStyle, cssVars]">
    <!-- 统一走控件坞（与 isay/404 同一套）：show-home 关掉，本页自己就是 / -->
    <FloatingControlDock
      :themes="themes" :current-theme="currentTheme" :glass-bg="theme.glassBg" :glass-border="theme.glassBorder"
      :text-color="theme.textPrimary" :is-dark="isDark" :is-light-bg="isLightBg" :primary-color="theme.primary" :secondary-color="theme.secondary"
      show-backend :show-home="false" @set-theme="setTheme" @toggle-dark="toggleDark"
    />

    <!-- 主内容 -->
    <h1 class="text-4xl font-light tracking-[6px] mb-12 transition-colors duration-300" :style="{ color: theme.textPrimary }">QAdmin</h1>
    <div class="grid grid-cols-1 sm:grid-cols-2 gap-4 w-full max-w-md">
      <router-link to="/isay" class="home-card group" :style="cardStyle">
        <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" class="w-6 h-6 mb-3 transition-colors duration-300" :style="{ color: theme.textSecondary }"><path d="M17 3a2.85 2.83 0 1 1 4 4L7.5 20.5 2 22l1.5-5.5Z"/></svg>
        <span class="text-lg font-light transition-colors duration-300" :style="{ color: theme.textPrimary }">{{ t('t_home_isay') }}</span>
        <span class="text-sm mt-1 transition-colors duration-300" :style="{ color: theme.textSecondary }">{{ t('t_home_isay_desc') }}</span>
      </router-link>
      <a href="/admin/dashboard" class="home-card group" :style="cardStyle">
        <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" class="w-6 h-6 mb-3 transition-colors duration-300" :style="{ color: theme.textSecondary }"><rect width="7" height="9" x="3" y="3" rx="1"/><rect width="7" height="5" x="14" y="3" rx="1"/><rect width="7" height="9" x="14" y="12" rx="1"/><rect width="7" height="5" x="3" y="16" rx="1"/></svg>
        <span class="text-lg font-light transition-colors duration-300" :style="{ color: theme.textPrimary }">{{ t('t_home_admin') }}</span>
        <span class="text-sm mt-1 transition-colors duration-300" :style="{ color: theme.textSecondary }">{{ t('t_home_admin_desc') }}</span>
      </a>
    </div>
  </div>
</template>

<script setup>
import { computed } from 'vue'
import { useI18n } from 'vue-i18n'

import { useTheme } from '@/client/theme/index.js'
import FloatingControlDock from '@/client/components/floating_control_dock.vue'

const { t } = useI18n()
const { themes, currentTheme, isDark, isLightBg, theme, cssVars, bgStyle, setTheme, toggleDark } = useTheme()

const cardStyle = computed(() => ({ background: theme.value.glassBg, border: `1px solid ${theme.value.glassBorder}` }))
</script>

<style scoped>
.home-card {
  display: flex;
  flex-direction: column;
  align-items: center;
  padding: 32px 24px;
  border-radius: 12px;
  text-decoration: none;
  transition: transform 0.2s, filter 0.2s;
  backdrop-filter: blur(12px);
}
.home-card:hover {
  transform: translateY(-2px);
  filter: brightness(1.08);
}
</style>

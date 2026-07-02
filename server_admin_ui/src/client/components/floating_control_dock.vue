<template>
  <FloatingDockShell ref="shellRef" storage-key="qadmin_dock_pos" :glass-bg="glassBg" :glass-border="glassBorder" :text-color="textColor">
    <slot />
    <DockThemeMenu :themes="themes" :current-theme="currentTheme" :glass-bg="glassBg" :glass-border="glassBorder" :text-color="textColor" :is-light-bg="isLightBg" @set-theme="emit('set-theme', $event)" />
    <button @click="emit('toggle-dark')"
      class="h-9 px-3 rounded-full backdrop-blur-xl flex items-center gap-1.5 transition-all active:scale-95 outline-none text-sm" :style="pillStyle">
      <Icon v-if="isDark" icon="lucide:moon" class="w-4 h-4 text-yellow-300" />
      <Icon v-else icon="lucide:sun" class="w-4 h-4 text-orange-500" />
      <span>{{ isDark ? t('t_light_mode') : t('t_dark_mode') }}</span>
    </button>
    <LangSwitcher :glass-bg="glassBg" :glass-border="glassBorder" :is-light-bg="isLightBg" :primary-color="primaryColor" :secondary-color="secondaryColor" />
    <router-link to="/"
      class="h-9 px-3 rounded-full backdrop-blur-xl flex items-center gap-1.5 transition-all active:scale-95 outline-none text-sm no-underline" :style="pillStyle">
      <Icon icon="lucide:home" class="w-4 h-4" />
      <span>{{ t('t_back_home') }}</span>
    </router-link>
    <span class="text-sm text-center select-none whitespace-nowrap" :style="{ color: textColor, opacity: 0.6 }">{{ versionLabel }}</span>
  </FloatingDockShell>
</template>

<script setup>
import { ref, computed } from 'vue'
import { useI18n } from 'vue-i18n'
import { Icon } from '@iconify/vue'

import { versionLabel, useInlineVersion } from '@/shared/libs/version_check.js'
import FloatingDockShell from './floating_dock_shell.vue'
import DockThemeMenu from './dock_theme_menu.vue'
import LangSwitcher from './lang_switcher.vue'

const shellRef = ref(null)
useInlineVersion(() => !!shellRef.value?.open)

const props = defineProps({
  themes: { type: Object, required: true },
  currentTheme: { type: String, required: true },
  glassBg: { type: String, required: true },
  glassBorder: { type: String, required: true },
  textColor: { type: String, required: true },
  isDark: { type: Boolean, required: true },
  isLightBg: { type: Boolean, required: true },
  primaryColor: { type: String, required: true },
  secondaryColor: { type: String, required: true },
})

const emit = defineEmits(['toggle-dark', 'set-theme'])
const { t } = useI18n()

const pillStyle = computed(() => ({ background: props.glassBg, border: `1px solid ${props.glassBorder}`, color: props.textColor }))
</script>

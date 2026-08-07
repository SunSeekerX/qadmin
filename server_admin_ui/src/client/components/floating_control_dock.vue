<template>
  <!-- 右下角控件坞：后端/主题/暗色/语言/回主页 内置五件套，外壳（定位/拖动/收起/方向）复用 FloatingDockShell -->
  <FloatingDockShell ref="shellRef" storage-key="qadmin_dock_pos" :glass-bg="glassBg" :glass-border="glassBorder" :text-color="textColor">
    <!-- 页面额外按钮插这里，排在内置控件上方 -->
    <slot />
    <!-- 后端节点切换：只作用于 client 站点(clientBackendId)，与 admin 后台各自独立。
         backend-disabled-ids 供「某域只在部分后端实现」时禁掉未实现的节点 -->
    <BackendSwitcher v-if="showBackend" :glass-bg="glassBg" :glass-border="glassBorder" :text-color="textColor" :is-light-bg="isLightBg" :disabled-ids="backendDisabledIds" />
    <DockThemeMenu v-if="showTheme" :themes="themes" :current-theme="currentTheme" :glass-bg="glassBg" :glass-border="glassBorder" :text-color="textColor" :is-light-bg="isLightBg" @set-theme="emit('set-theme', $event)" />
    <button v-if="showDark" @click="emit('toggle-dark')"
      class="h-9 px-3 rounded-full backdrop-blur-xl flex items-center gap-1.5 transition-all active:scale-95 outline-none text-sm" :style="pillStyle">
      <Icon v-if="isDark" icon="lucide:moon" class="w-4 h-4 text-yellow-300" />
      <Icon v-else icon="lucide:sun" class="w-4 h-4 text-orange-500" />
      <span>{{ isDark ? t('t_light_mode') : t('t_dark_mode') }}</span>
    </button>
    <LangSwitcher v-if="showLang" :glass-bg="glassBg" :glass-border="glassBorder" :is-light-bg="isLightBg" :primary-color="primaryColor" :secondary-color="secondaryColor" />
    <router-link v-if="showHome" to="/"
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
import BackendSwitcher from './backend_switcher.vue'
import DockThemeMenu from './dock_theme_menu.vue'
import LangSwitcher from './lang_switcher.vue'

const shellRef = ref(null)
// 坞收起时坞内版本号节点被卸载，仅展开态才算「可见」，否则让全局徽章兜底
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
  showTheme: { type: Boolean, default: true },
  showDark: { type: Boolean, default: true },
  showLang: { type: Boolean, default: true },
  showHome: { type: Boolean, default: true },
  // 默认关：首页自己就是 /，不需要「回主页」也不一定需要切后端，由各页显式开
  showBackend: { type: Boolean, default: false },
  backendDisabledIds: { type: Array, default: () => [] },
})

const emit = defineEmits(['toggle-dark', 'set-theme'])
const { t } = useI18n()

const pillStyle = computed(() => ({ background: props.glassBg, border: `1px solid ${props.glassBorder}`, color: props.textColor }))
</script>

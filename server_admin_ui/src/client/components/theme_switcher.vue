<template>
  <!-- 桌面端主题切换器 -->
  <div v-if="!compact" :class="[vertical ? 'fixed top-30 left-4 z-50 px-2 py-1.5 rounded-xl backdrop-blur-md glass-card !p-2' : 'hidden xl:block fixed top-4 left-4 z-50 px-2 py-1.5 rounded-xl backdrop-blur-md glass-card !p-2']">
    <div :class="vertical ? 'flex flex-col gap-1' : 'flex gap-2'">
      <div v-for="(t, key) in themes" :key="key"
        :class="vertical ? 'flex items-center gap-1.5 cursor-pointer group px-1 py-0.5 rounded-lg' : 'flex flex-col items-center gap-1 cursor-pointer group'"
        @click="emit('update:currentTheme', key)">
        <div class="w-5 h-5 rounded-full border-2 transition-all group-hover:scale-110 flex-shrink-0"
          :class="currentTheme === key ? (isLightBg ? 'border-gray-800 scale-110 ring-2 ring-gray-400/30' : 'border-white scale-110 ring-2 ring-white/30') : (isLightBg ? 'border-gray-400/50' : 'border-white/30')"
          :style="{ background: `linear-gradient(135deg, ${t.light.primary}, ${t.light.secondary})` }">
        </div>
        <span :class="[vertical ? 'text-sm whitespace-nowrap' : 'text-sm', 'transition-all', currentTheme === key ? 't-text' : 't-text-muted group-hover:t-text-secondary']">{{ $t(t.nameKey) }}</span>
      </div>
    </div>
  </div>

  <!-- 移动端/紧凑主题切换器 -->
  <div v-if="!vertical" :class="compact ? 'fixed bottom-4 left-4 z-50' : 'xl:hidden fixed bottom-4 left-4 z-50'">
    <button @click="menuOpen = !menuOpen" class="h-8 px-2 rounded-full glass-card !p-0 !px-2 flex items-center gap-1 shadow-lg">
      <div class="w-4 h-4 rounded-full border-2"
        :class="isLightBg ? 'border-gray-400/50' : 'border-white/50'"
        :style="{ background: `linear-gradient(135deg, ${themes[currentTheme].light.primary}, ${themes[currentTheme].light.secondary})` }">
      </div>
      <span class="text-sm sm:text-sm" :class="isLightBg ? 'text-gray-700' : 'text-white/90'">{{ $t(themes[currentTheme].nameKey) }}</span>
    </button>
    <Transition name="theme-menu">
      <div v-if="menuOpen" class="absolute bottom-14 left-0 glass-card !p-3 rounded-xl shadow-xl max-h-[60vh] overflow-y-auto">
        <div class="text-sm font-semibold t-text mb-2">{{ $t('t_title_select_theme') }}</div>
        <div class="flex flex-col gap-1">
          <div v-for="(t, key) in themes" :key="key"
            class="flex items-center gap-3 cursor-pointer group px-2 py-1.5 rounded-lg"
            :class="isLightBg ? 'hover:bg-black/5' : 'hover:bg-white/10'"
            @click="emit('update:currentTheme', key); menuOpen = false">
            <div class="w-6 h-6 rounded-full border-2 transition-all group-hover:scale-110 flex-shrink-0"
              :class="currentTheme === key ? (isLightBg ? 'border-gray-800 scale-110 ring-2 ring-gray-400/30' : 'border-white scale-110 ring-2 ring-white/30') : (isLightBg ? 'border-gray-400/50' : 'border-white/30')"
              :style="{ background: `linear-gradient(135deg, ${t.light.primary}, ${t.light.secondary})` }">
            </div>
            <span class="text-sm transition-all whitespace-nowrap" :class="currentTheme === key ? 't-text font-medium' : 't-text-secondary'">{{ $t(t.nameKey) }}</span>
          </div>
        </div>
      </div>
    </Transition>
  </div>

  <!-- 暗色模式切换 -->
  <div v-if="!hideDarkToggle" :class="compact ? 'fixed z-50 right-4 bottom-4' : 'fixed z-50 right-4 bottom-4 sm:bottom-auto sm:top-4'">
    <DarkModeToggle :is-dark="isDark" @toggle="emit('update:isDark', !isDark)" />
  </div>
</template>

<script setup>
import { ref } from 'vue'
import { useI18n } from 'vue-i18n'

import DarkModeToggle from './dark_mode_toggle.vue'

useI18n()

defineProps({
  themes: { type: Object, required: true },
  currentTheme: { type: String, required: true },
  isDark: { type: Boolean, required: true },
  isLightBg: { type: Boolean, required: true },
  vertical: { type: Boolean, default: false },
  compact: { type: Boolean, default: false },
  hideDarkToggle: { type: Boolean, default: false },
})

const emit = defineEmits(['update:currentTheme', 'update:isDark'])

const menuOpen = ref(false)
</script>

<style scoped>
.theme-menu-enter-active,
.theme-menu-leave-active {
  transition: all 0.2s ease;
}

.theme-menu-enter-from,
.theme-menu-leave-to {
  opacity: 0;
  transform: translateY(10px) scale(0.95);
}
</style>

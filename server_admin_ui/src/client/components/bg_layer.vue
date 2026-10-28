<template>
  <!-- 仅 neonHK 用 fixed 实景底; 其它主题(含 liquid_glass)背景铺在页面根 bgStyle, 随 min-h-screen 长高防断层 -->
  <div v-if="bgSrc" class="fixed inset-0 -z-10 overflow-hidden pointer-events-none">
    <div class="absolute inset-0" :style="imgStyle"></div>
    <div class="absolute inset-0" :style="overlayStyle"></div>
  </div>
</template>

<script setup>
import { computed } from 'vue'

import { useTheme } from '../theme/index.js'
import { useDisplaySettings } from '@/client/theme/display.js'

const { currentTheme, isDark } = useTheme()
const { contrastEnhanced } = useDisplaySettings()

const bgSrc = computed(() => {
  if (currentTheme.value !== 'neonHK' || contrastEnhanced.value) return null
  return isDark.value ? '/bg/hk_night.jpg' : '/bg/hk_day.jpg'
})

const imgStyle = computed(() => ({
  backgroundImage: `url(${bgSrc.value})`,
  backgroundSize: 'cover',
  backgroundPosition: 'center',
  transform: 'scale(1.08)',
  filter: isDark.value ? 'blur(2px) brightness(0.6)' : 'blur(5px) brightness(0.9) saturate(1.1)',
}))

const overlayStyle = computed(() => ({
  background: isDark.value ? 'rgba(8, 6, 15, 0.48)' : 'rgba(230, 244, 255, 0.22)',
}))
</script>

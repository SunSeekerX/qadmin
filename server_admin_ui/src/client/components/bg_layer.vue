<template>
  <div v-if="bgSrc" class="fixed inset-0 -z-10 overflow-hidden">
    <!-- 图片层：scale(1.05) 避免 blur 边缘露白 -->
    <div class="absolute inset-0" :style="imgStyle"></div>
    <!-- 颜色遮罩层 -->
    <div class="absolute inset-0" :style="overlayStyle"></div>
  </div>
</template>

<script setup>
import { computed } from 'vue'

import { useTheme } from '../theme/index.js'

const { currentTheme, isDark } = useTheme()

const bgSrc = computed(() => {
  if (currentTheme.value !== 'neonHK') return null
  return isDark.value ? '/bg/hk_night.jpg' : '/bg/hk_day.jpg'
})

const imgStyle = computed(() => ({
  backgroundImage: `url(${bgSrc.value})`,
  backgroundSize: 'cover',
  backgroundPosition: 'center',
  transform: 'scale(1.08)',
  filter: isDark.value
    ? 'blur(2px) brightness(0.6)'
    : 'blur(5px) brightness(0.9) saturate(1.1)',
}))

const overlayStyle = computed(() => ({
  background: isDark.value
    ? 'rgba(8, 6, 15, 0.48)'
    : 'rgba(230, 244, 255, 0.22)',
}))
</script>

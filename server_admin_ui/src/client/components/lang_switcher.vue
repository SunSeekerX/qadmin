<template>
  <div class="relative" ref="containerRef">
    <button ref="triggerRef" @click="toggle" class="h-9 px-2.5 rounded-full flex items-center gap-1.5 cursor-pointer transition-all backdrop-blur-md" :style="{ background: glassBg, border: `1px solid ${glassBorder}` }">
      <span class="text-base" :class="isLightBg ? 'text-gray-700' : 'text-white/90'">{{ currentLocale?.flag }}</span>
      <span class="hidden sm:inline text-sm" :class="isLightBg ? 'text-gray-700' : 'text-white/90'">{{ currentLocale?.name }}</span>
      <Icon icon="lucide:chevron-down" class="w-3 h-3 transition-transform" :class="isLightBg ? 'text-gray-500' : 'text-white/60'" :style="{ transform: open ? 'rotate(180deg)' : '' }" />
    </button>
    <Transition name="lang-dropdown">
      <div v-if="open" class="absolute p-1 rounded-xl flex flex-col gap-1 backdrop-blur-md" :class="[placeUp ? 'bottom-full mb-2' : 'top-full mt-2', alignLeft ? 'left-0' : 'right-0']" :style="{ background: glassBg, border: `1px solid ${glassBorder}`, width: `min(140px, ${maxWidth}px)`, maxHeight: `${maxHeight}px`, overflowY: 'auto' }">
        <button v-for="loc in locales" :key="loc.code" @click="switchTo(loc.code)"
          class="w-full px-3 py-2 rounded-lg text-left text-sm flex items-center gap-2 transition-all border-none"
          :class="[locale === loc.code ? 'text-white' : 't-text-secondary']"
          :style="locale === loc.code ? { background: `linear-gradient(135deg, ${primaryColor}, ${secondaryColor})` } : { background: 'transparent' }">
          <span>{{ loc.flag }}</span>
          <span class="flex-1">{{ loc.name }}</span>
          <Icon v-if="locale === loc.code" icon="lucide:check" class="w-4 h-4" />
        </button>
      </div>
    </Transition>
  </div>
</template>

<script setup>
import { ref, computed, onMounted, onUnmounted } from 'vue'
import { useI18n } from 'vue-i18n'
import { Icon } from '@iconify/vue'

import { locales, saveLocale } from '../i18n/index.js'
import { useDropdownPlacement } from './use_dropdown_placement.js'

defineProps({
  glassBg: { type: String, default: 'rgba(40, 40, 50, 0.95)' },
  glassBorder: { type: String, default: 'rgba(255, 255, 255, 0.15)' },
  isLightBg: { type: Boolean, default: false },
  primaryColor: { type: String, default: '#7faaaf' },
  secondaryColor: { type: String, default: '#5d8a8e' },
})

const { locale } = useI18n()
const open = ref(false)
const containerRef = ref(null)
const triggerRef = ref(null)
const { placeUp, maxHeight, alignLeft, maxWidth, measure } = useDropdownPlacement(open, triggerRef)

// 打开前按真实可用空间定位，避免越界
const toggle = () => {
  if (!open.value) measure()
  open.value = !open.value
}

const currentLocale = computed(() => locales.find(l => l.code === locale.value))

const switchTo = (code) => {
  locale.value = code
  saveLocale(code)
  open.value = false
}

const handleClickOutside = (e) => {
  if (containerRef.value && !containerRef.value.contains(e.target)) {
    open.value = false
  }
}

// 用 pointerdown 而非 click：触摸端点外/按住手柄拖坞时也能立即关闭
onMounted(() => document.addEventListener('pointerdown', handleClickOutside))
onUnmounted(() => document.removeEventListener('pointerdown', handleClickOutside))
</script>

<style scoped>
.lang-dropdown-enter-active,
.lang-dropdown-leave-active {
  transition: all 0.15s ease;
}
.lang-dropdown-enter-from,
.lang-dropdown-leave-to {
  opacity: 0;
  transform: translateY(-4px);
}
</style>

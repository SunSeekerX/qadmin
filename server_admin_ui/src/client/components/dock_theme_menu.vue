<template>
  <!-- 坞内主题切换：独立子组件，随坞收起被 v-if 卸载即重置 open；方向/对齐/限高限宽按真实可用空间自定位 -->
  <div ref="rootRef" class="relative">
    <button ref="triggerRef" @click="toggle"
      class="h-9 px-3 rounded-full backdrop-blur-xl flex items-center gap-1.5 transition-all active:scale-95 outline-none text-sm" :style="pillStyle">
      <span class="w-4 h-4 rounded-full border" :class="isLightBg ? 'border-gray-400/50' : 'border-white/50'"
        :style="{ background: `linear-gradient(135deg, ${themes[currentTheme].light.primary}, ${themes[currentTheme].light.secondary})` }"></span>
      <span>{{ t(themes[currentTheme].nameKey) }}</span>
    </button>
    <Transition name="dock-menu">
      <div v-if="open" class="absolute p-2 rounded-xl shadow-xl backdrop-blur-xl" :class="[placeUp ? 'bottom-full mb-2' : 'top-full mt-2', alignLeft ? 'left-0' : 'right-0']" :style="{ background: glassBg, border: `1px solid ${glassBorder}`, width: `min(150px, ${maxWidth}px)`, maxHeight: `${maxHeight}px`, overflowY: 'auto' }">
        <div class="text-sm font-semibold t-text mb-1.5 px-1">{{ t('t_title_select_theme') }}</div>
        <button v-for="(th, key) in themes" :key="key" @click="pick(key)"
          class="w-full px-2 py-1.5 rounded-lg flex items-center gap-2 text-left text-sm border-none cursor-pointer transition-all bg-transparent"
          :class="isLightBg ? 'hover:bg-black/5' : 'hover:bg-white/10'">
          <span class="w-5 h-5 rounded-full border-2 flex-shrink-0"
            :class="currentTheme === key ? (isLightBg ? 'border-gray-800' : 'border-white') : (isLightBg ? 'border-gray-400/50' : 'border-white/30')"
            :style="{ background: `linear-gradient(135deg, ${th.light.primary}, ${th.light.secondary})` }"></span>
          <span :class="currentTheme === key ? 't-text font-medium' : 't-text-secondary'">{{ t(th.nameKey) }}</span>
        </button>
      </div>
    </Transition>
  </div>
</template>

<script setup>
import { ref, computed, onMounted, onUnmounted } from 'vue'
import { useI18n } from 'vue-i18n'

import { useDropdownPlacement } from './use_dropdown_placement.js'

const props = defineProps({
  themes: { type: Object, required: true },
  currentTheme: { type: String, required: true },
  glassBg: { type: String, required: true },
  glassBorder: { type: String, required: true },
  textColor: { type: String, required: true },
  isLightBg: { type: Boolean, required: true },
})

const emit = defineEmits(['set-theme'])
const { t } = useI18n()
const pillStyle = computed(() => ({ background: props.glassBg, border: `1px solid ${props.glassBorder}`, color: props.textColor }))

const open = ref(false)
const rootRef = ref(null)
const triggerRef = ref(null)
const { placeUp, maxHeight, alignLeft, maxWidth, measure } = useDropdownPlacement(open, triggerRef)

// 打开前按真实可用空间定位，避免越界
const toggle = () => {
  if (!open.value) measure()
  open.value = !open.value
}

const pick = (key) => {
  emit('set-theme', key)
  open.value = false
}

// 用 pointerdown 而非 click：触摸端点外/按住手柄拖坞时也能立即关闭
const handleClickOutside = (e) => {
  if (rootRef.value && !rootRef.value.contains(e.target)) open.value = false
}

onMounted(() => document.addEventListener('pointerdown', handleClickOutside))
onUnmounted(() => document.removeEventListener('pointerdown', handleClickOutside))
</script>

<style scoped>
.dock-menu-enter-active,
.dock-menu-leave-active {
  transition: all 0.15s ease;
}
.dock-menu-enter-from,
.dock-menu-leave-to {
  opacity: 0;
  transform: translateY(8px);
}
</style>

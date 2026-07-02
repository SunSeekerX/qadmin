<template>
  <button @click="emit('toggle')" :class="['rounded-full flex items-center justify-center transition-all active:scale-95 outline-none glass-card !p-0 cursor-pointer border-none', sizeClass]">
    <Icon v-if="isDark" icon="lucide:moon" :class="['drop-shadow-md text-yellow-300', iconClass]" />
    <Icon v-else icon="lucide:sun" :class="['drop-shadow-sm text-orange-500', iconClass]" />
  </button>
</template>

<script setup>
import { computed } from 'vue'
import { Icon } from '@iconify/vue'

const props = defineProps({
  isDark: { type: Boolean, required: true },
  size: { type: String, default: 'md' },
})

const emit = defineEmits(['toggle'])

const sizeClass = computed(() => props.size === 'sm' ? 'w-8 h-8' : 'w-10 h-10')
const iconClass = computed(() => props.size === 'sm' ? 'w-4 h-4' : 'w-5 h-5')
</script>

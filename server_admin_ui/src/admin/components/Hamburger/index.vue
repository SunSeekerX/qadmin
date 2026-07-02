<template>
  <div class="px-[15px]" @click="toggleClick">
    <Icon icon="lucide:menu" class="inline-block w-5 h-5 align-middle" :class="{ 'rotate-180': isActive }" />
  </div>
</template>

<script setup>
defineProps({
  isActive: {
    type: Boolean,
    default: false,
  },
})

const emit = defineEmits()
const toggleClick = () => {
  emit('toggleClick')
}
</script>

<template>
  <div @click="toggleClick">
    <Icon icon="lucide:menu" class="inline-block align-middle" :style="{ width: 'var(--admin-navbar-hamburger-icon-size)', height: 'var(--admin-navbar-hamburger-icon-size)' }" :class="{ 'rotate-180': isActive }" />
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

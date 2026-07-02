<template>
  <Icon v-if="resolved.type === 'iconify'" class="menu-icon w-[1em] h-[1em] fill-current align-[-2px]" :icon="resolved.name" />
  <svg-icon v-else-if="resolved.type === 'svg'" class="menu-icon w-[1em] h-[1em] fill-current align-[-2px]" :icon-class="resolved.name" />
</template>

<script setup>
import { Icon } from '@iconify/vue'

import { ICON_MAP } from './iconMap.js'

const props = defineProps({
  iconClass: { type: String, default: '' },
})

// 解析图标来源: svg: 前缀走本地 svg; 含 : 的 iconify 名(如 lucide:xxx)直接用; ICON_MAP 别名映射到 iconify 名; 其余旧名兜底 svg
const resolved = computed(() => {
  const icon = props.iconClass
  if (!icon || icon === '#') return { type: 'none', name: '' }
  if (icon.startsWith('svg:')) return { type: 'svg', name: icon.slice(4) }
  if (icon.includes(':')) return { type: 'iconify', name: icon }
  const mapped = ICON_MAP[icon]
  if (mapped) return { type: 'iconify', name: mapped }
  return { type: 'svg', name: icon }
})
</script>

<template>
  <!-- 全局版本号徽章：仅当「当前路由 path」没有自带版本号的组件登记时显示，兜底各页右下角 -->
  <span v-if="!hasInlineVersionFor(route.path)" class="version-badge">{{ versionLabel }}</span>
</template>

<script setup>
import { useRoute } from 'vue-router'

import { versionLabel, hasInlineVersionFor } from '@/shared/libs/version_check.js'

const route = useRoute()
</script>

<style scoped>
.version-badge {
  position: fixed;
  z-index: 100;
  right: 10px;
  bottom: 10px;
  padding: 2px 8px;
  color: var(--t-text-muted, #909399);
  font-size: var(--admin-font-reference, 14px);
  opacity: 0.55;
  user-select: none;
  pointer-events: none;
}
</style>

<script setup>
import { computed, onMounted } from 'vue'
import { useRoute } from 'vue-router'

import { startVersionCheck, versionLabel, hasInlineVersionFor } from '@/shared/libs/version_check.js'
import BackendUnavailable from '@/client/components/backend_unavailable.vue'
import DisplaySettings from '@/client/components/display_settings.vue'
import BgLayer from '@/client/components/bg_layer.vue'
import { useTheme } from '@/client/theme/index.js'
import { useDisplaySettings } from '@/client/theme/display.js'
import { useDisplayRoot } from '@/shared/libs/use_display_preferences.js'

const route = useRoute()
const { isLightBg } = useTheme()
useDisplayRoot('client', useDisplaySettings(), computed(() => !isLightBg.value))
onMounted(() => startVersionCheck())
</script>

<template>
  <BgLayer />
  <router-view />
  <div class="fixed bottom-4 left-4 z-[80]"><DisplaySettings /></div>
  <span v-if="!hasInlineVersionFor(route.path)" class="client-version-badge">{{ versionLabel }}</span>
  <!-- 后端故障蒙层常驻：故障态由各页请求实例上的 gateHttp 置位，自身 Teleport 到 body 且平时不渲染 -->
  <BackendUnavailable />
</template>

<style>
.client-version-badge {
  position: fixed;
  z-index: 100;
  right: 10px;
  bottom: 10px;
  padding: 2px 8px;
  color: var(--text-secondary, #909399);
  font-size: var(--client-base-font-size, 14px);
  opacity: 0.55;
  user-select: none;
  pointer-events: none;
}
</style>

<style>
@import url('@/shared/fonts/inter/inter_local.css');

:root {
  --t-font-family: 'Nunito', 'Yuanti SC', '圆体-简', 'STYuanti-SC', 'GenSenRounded2 TW', 'GenSenRounded2 JP', 'HarmonyOS Sans SC', 'PingFang SC', 'Microsoft YaHei', sans-serif;
  --t-font-mono: 'JetBrains Mono', 'Fira Code', monospace;
  --admin-text-shadow: 0px 0px 1px #acacac;
}

html,
body,
#app {
  height: 100%;
}

html {
  font-family: var(--t-font-family);
  font-weight: 500;
  -webkit-font-smoothing: antialiased;
  -moz-osx-font-smoothing: grayscale;
}

body {
  font-size: var(--client-base-font-size, 14px);
  font-feature-settings: 'tnum';
  text-shadow: var(--admin-text-shadow);
  text-rendering: optimizeLegibility;
}

*,
*::before,
*::after {
  box-sizing: border-box;
}

a {
  color: inherit;
  text-decoration: none;
}
img {
  max-width: 100%;
}
</style>

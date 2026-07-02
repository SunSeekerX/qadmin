<!-- src/views/biz/components/admin_tab_page.vue -->
<!-- biz 管理页通用外壳: 顶部统计槽(可选) + 左侧折叠导航(SideTabNav) + 右侧内容槽 -->
<!-- 桌面端固定高度各自滚动, 移动端正常文档流; headerOffset/固定高度/导航移动抽屉全部内置 -->
<!-- 用法:
       <AdminTabPage :groups="navGroups" :active-tab="activeTab" nav-width="w-46" @switch="switchTab">
         <template #stats>...统计区(可选)...</template>
         <router-view />            // 默认插槽 = 右侧内容
       </AdminTabPage>
       // 页面级弹窗作为兄弟根节点放在 <AdminTabPage> 之后(el-dialog teleport 到 body) -->
<template>
  <div class="admin-tab-page p-2 md:p-4" :style="{ '--header-offset': headerOffset }">
    <div v-if="$slots.stats" class="shrink-0">
      <slot name="stats" />
    </div>
    <!-- 主内容区: 侧边栏 + 内容 -->
    <div class="flex-1 min-h-0 overflow-hidden bg-t-surface rounded-lg shadow-md border flex flex-col md:flex-row">
      <SideTabNav :groups="groups" :active-tab="activeTab" :width="navWidth" @switch="(name) => emit('switch', name)" />
      <div class="admin-tab-content flex-1 min-w-0 overflow-y-auto p-2 md:p-4">
        <slot />
      </div>
    </div>
    <!-- 页面级弹窗等浮层: 在根内、滚动内容外, 保证页面单一根节点(供 RouterView Transition 动画) -->
    <slot name="overlay" />
  </div>
</template>

<script setup>
import { computed } from 'vue'

import useSettingsStore from '@/admin/store/modules/settings.js'
import SideTabNav from './side_tab_nav.vue'

const props = defineProps({
  groups: { type: Array, required: true },
  activeTab: { type: String, default: '' },
  navWidth: { type: String, default: 'w-40' },
})
const emit = defineEmits(['switch'])

const settingsStore = useSettingsStore()
// 头部高度: navbar 50px + tagsView 34px(可选), 用于桌面端固定高度
const headerOffset = computed(() => settingsStore.tagsView ? '84px' : '50px')
</script>

<style scoped lang="scss">
// 桌面端: 固定高度, 侧栏与内容各自独立滚动; 移动端: 正常文档流
.admin-tab-page {
  display: flex;
  flex-direction: column;
  @media (min-width: 768px) {
    height: calc(100vh - var(--header-offset, 84px) - 16px);
    overflow: hidden;
  }
}
// scrollbar 美化(UnoCSS 无法覆盖)
.admin-tab-content {
  scrollbar-width: thin;
  scrollbar-color: #cbd5e1 transparent;
}
html.dark .admin-tab-content {
  scrollbar-color: #555 transparent;
}
</style>

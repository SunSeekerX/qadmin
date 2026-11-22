<template>
  <div :class="classObj" class="app-wrapper">
    <div v-if="device === 'mobile' && sidebar.opened" class="drawer-bg" @click="handleClickOutside" />
    <sidebar v-if="!sidebar.hide" class="sidebar-container" />
    <div :class="{ hasTagsRow: tagsViewPlacement === 'row', sidebarHide: sidebar.hide }" class="main-container">
      <div :class="{ 'fixed-header': fixedHeader }">
        <navbar @setLayout="setLayout" />
        <tags-view v-if="tagsViewPlacement === 'row'" />
      </div>
      <app-main />
      <settings ref="settingRef" />
    </div>
  </div>
</template>

<script setup>
import { useWindowSize } from '@vueuse/core'

import defaultSettings from '@/admin/settings.js'
import useAppStore, { MOBILE_WIDTH } from '@/admin/store/modules/app.js'
import useSettingsStore from '@/admin/store/modules/settings.js'
import Sidebar from './components/Sidebar/index.vue'
import { AppMain, Navbar, Settings, TagsView } from './components/index.js'

const settingsStore = useSettingsStore()
const sidebar = computed(() => useAppStore().sidebar)
const device = computed(() => useAppStore().device)
const tagsViewPlacement = computed(() => settingsStore.tagsViewPlacement)
const fixedHeader = computed(() => settingsStore.fixedHeader)

const classObj = computed(() => ({
  hideSidebar: !sidebar.value.opened,
  openSidebar: sidebar.value.opened,
  withoutAnimation: sidebar.value.withoutAnimation,
  mobile: device.value === 'mobile',
}))

const { width } = useWindowSize()

// 只监听宽度变化，避免依赖 sidebar.opened：否则移动端点开侧栏会立刻被这个 effect 再次关掉
watch(
  width,
  (newWidth, oldWidth) => {
    if (newWidth - 1 < MOBILE_WIDTH) {
      useAppStore().toggleDevice('mobile')
      useAppStore().closeSideBar({ withoutAnimation: true })
    } else {
      useAppStore().toggleDevice('desktop')
      if (oldWidth != null && oldWidth - 1 < MOBILE_WIDTH) {
        useAppStore().sidebar.opened = true
        useAppStore().sidebar.withoutAnimation = true
      }
    }
  },
  { immediate: true },
)

function handleClickOutside() {
  useAppStore().closeSideBar({ withoutAnimation: false })
}

const settingRef = ref(null)
function setLayout() {
  settingRef.value.openSetting()
}
</script>

<style lang="scss" scoped>
@use '../assets/styles/mixin' as *;
@use '../assets/styles/variables.module' as *;

.app-wrapper {
  position: relative;
  width: 100%;
  height: 100%;

  @include clearfix;
}

// 头部总高唯一口径：AppMain 占位与各页面固定高度/移动抽屉偏移统一读 --admin-header-height
.main-container {
  --admin-header-height: var(--t-navbar-height);

  &.hasTagsRow {
    --admin-header-height: calc(var(--t-navbar-height) + var(--t-tagsview-height));
  }
}

.drawer-bg {
  // 锚视口而非 wrapper：文档滚动到任意位置打开侧边栏，遮罩都盖住当前屏
  position: fixed;
  z-index: 999;
  top: 0;
  left: 0;
  width: 100%;
  height: 100%;
  opacity: 0.3;
  background: #000;
}

.fixed-header {
  position: fixed;
  z-index: 9;
  top: 0;
  right: 0;
  width: calc(100% - var(--admin-sidebar-width));
  transition: width 0.28s;
}

.hideSidebar .fixed-header {
  width: calc(100% - var(--admin-sidebar-collapsed-width));
}

.sidebarHide .fixed-header {
  width: 100%;
}

.mobile .fixed-header {
  width: 100%;
}
</style>

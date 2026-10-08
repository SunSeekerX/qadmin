<template>
  <section class="app-main">
    <router-view v-slot="{ Component, route }">
      <transition name="fade-transform" mode="out-in">
        <keep-alive :include="tagsViewStore.cachedViews">
          <component v-if="!route.meta.link" :is="Component" :key="route.path" />
        </keep-alive>
      </transition>
    </router-view>
    <iframe-toggle />
  </section>
</template>

<script setup>
import useTagsViewStore from '@/admin/store/modules/tagsView.js'
import iframeToggle from './IframeToggle/index.vue'

const tagsViewStore = useTagsViewStore()
</script>

<style lang="scss" scoped>
.app-main {
  position: relative;
  width: 100%;

  /* --admin-header-height 由 layout/index.vue 按标签栏位置派生 */
  min-height: calc(100vh - var(--admin-header-height));
  overflow: hidden;
}

.fixed-header + .app-main {
  padding-top: var(--admin-header-height);
}
</style>

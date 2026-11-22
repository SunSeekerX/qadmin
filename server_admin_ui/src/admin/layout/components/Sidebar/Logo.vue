<template>
  <div class="sidebar-logo-container" :class="{ collapse: collapse }">
    <transition name="sidebarLogoFade">
      <router-link v-if="collapse" key="collapse" class="sidebar-logo-link" to="/admin/dashboard">
        <img v-if="logo" :src="logo" class="sidebar-logo" />
        <h1 v-else class="sidebar-title">{{ title }}</h1>
      </router-link>
      <router-link v-else key="expand" class="sidebar-logo-link" to="/admin/dashboard">
        <img v-if="logo" :src="logo" class="sidebar-logo" />
        <h1 class="sidebar-title">{{ title }}</h1>
      </router-link>
    </transition>
  </div>
</template>

<script setup>
import logo from '@/admin/assets/logo/logo.webp'
import { env } from '@/shared/libs/env.js'

defineProps({
  collapse: {
    type: Boolean,
    required: true,
  },
})

const title = env.siteName
</script>

<style lang="scss" scoped>
.sidebarLogoFade-enter-active {
  transition: opacity 1.5s;
}

.sidebarLogoFade-enter,
.sidebarLogoFade-leave-to {
  opacity: 0;
}

.sidebar-logo-container {
  position: relative;
  width: 100%;
  height: var(--t-navbar-height);
  overflow: hidden;
  background: var(--t-sidebar-logo-bg);
  line-height: var(--t-navbar-height);
  text-align: center;

  & .sidebar-logo-link {
    width: 100%;
    height: 100%;

    & .sidebar-logo {
      width: var(--admin-navbar-logo-size);
      height: var(--admin-navbar-logo-size);
      margin-right: calc(var(--admin-navbar-item-padding) * 1.5);
      vertical-align: middle;
    }

    & .sidebar-title {
      display: inline-block;
      margin: 0;
      color: var(--t-sidebar-logo-text);
      font-size: var(--admin-font-reference);
      font-weight: var(--t-font-weight-medium);
      line-height: var(--t-navbar-height);
      vertical-align: middle;
    }
  }

  &.collapse {
    .sidebar-logo {
      margin-right: 0;
    }
  }
}
</style>

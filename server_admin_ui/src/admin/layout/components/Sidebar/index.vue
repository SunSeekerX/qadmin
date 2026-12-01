<template>
  <div ref="sidebarRoot" :class="{ 'has-logo': showLogo }">
    <logo v-if="showLogo" :collapse="isCollapse" />
    <el-scrollbar wrap-class="scrollbar-wrapper">
      <el-menu
        :key="menuKey"
        :default-active="activeMenu"
        :collapse="isCollapse"
        :unique-opened="uniqueOpened"
        :default-openeds="defaultOpeneds"
        :collapse-transition="false"
        mode="vertical"
        @open="onMenuOpen"
        @close="onMenuClose"
      >
        <sidebar-item
          v-for="(route, index) in sidebarRouters"
          :key="route.path + index"
          :item="route"
          :base-path="route.path"
        />
      </el-menu>
    </el-scrollbar>
    <div class="sidebar-version" @click="onCheckUpdate">
      <template v-if="isCollapse">v{{ appVersion }}</template>
      <template v-else>
        <div>v{{ appVersion }}</div>
        <div v-if="buildTime || buildHash" class="sidebar-build-time">
          <span v-if="buildTime">{{ buildTime }}</span>
          <span v-if="buildTime && buildHash"> - </span>
          <span v-if="buildHash">{{ buildHash }}</span>
        </div>
      </template>
    </div>
  </div>
</template>

<script setup>
import useAppStore from '@/admin/store/modules/app.js'
import useSettingsStore from '@/admin/store/modules/settings.js'
import usePermissionStore from '@/admin/store/modules/permission.js'
import { isExternal } from '@/admin/libs/validate.js'
import { getNormalPath } from '@/admin/libs/utils.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'
import { appVersion, buildTime, buildHash, checkForUpdates, useInlineVersion } from '@/shared/libs/version_check.js'
import { useAdaptiveSidebarWidth } from '@/admin/libs/adaptive_nav_width.js'
import Logo from './Logo.vue'
import SidebarItem from './SidebarItem.vue'

const route = useRoute()
const appStore = useAppStore()
const settingsStore = useSettingsStore()
const permissionStore = usePermissionStore()

const sidebarRouters = computed(() => permissionStore.sidebarRouters)
const sidebarRoot = ref(null)
useAdaptiveSidebarWidth(sidebarRouters, sidebarRoot)
const showLogo = computed(() => settingsStore.sidebarLogo)
const isCollapse = computed(() => !appStore.sidebar.opened)
// 手风琴与展开全部语义互斥，展开全部优先：兜底旧配置两者同真的情况
const uniqueOpened = computed(() => !settingsStore.menuExpandAll && settingsStore.menuUniqueOpened)

// 移动端收起时整个侧边栏被平移出屏幕，版本号不可见，撤销登记让全局徽章兜底
const versionVisible = computed(() => !(appStore.device === 'mobile' && !appStore.sidebar.opened))
useInlineVersion(versionVisible)

// 事件回调里的异步调用带 catch 防 unhandled rejection（checkForUpdates 内含 EP 动态 import，可能加载失败）
const onCheckUpdate = () => checkForUpdates().catch((e) => console.error(e))

const activeMenu = computed(() => {
  const { meta, path } = route
  // if set path, the sidebar will highlight the path you set
  if (meta.activeMenu) {
    return meta.activeMenu
  }
  return path
})

// 记住展开的子菜单：索引来自 el-menu 的 open/close 事件，统一 storage 持久化(引擎自处理 JSON/损坏兜底)
const openedMenus = ref(storage.get(SysKeys.sidebarOpened, []))
const saveOpened = () => storage.set(SysKeys.sidebarOpened, openedMenus.value)

const onMenuOpen = (index) => {
  if (settingsStore.menuExpandAll) return
  if (!openedMenus.value.includes(index)) {
    openedMenus.value.push(index)
    saveOpened()
  }
}
const onMenuClose = (index) => {
  if (settingsStore.menuExpandAll) return
  const i = openedMenus.value.indexOf(index)
  if (i !== -1) {
    openedMenus.value.splice(i, 1)
    saveOpened()
  }
}

// 复刻 SidebarItem 的 index 生成规则，收集所有会渲染成 el-sub-menu 的 index
const resolveIndex = (routePath, basePath) => {
  if (isExternal(routePath)) return routePath
  if (isExternal(basePath)) return basePath
  return getNormalPath(basePath + '/' + routePath)
}
const collectSubMenu = (item, basePath, acc) => {
  if (item.hidden) return
  const showingChildren = (item.children || []).filter((child) => !child.hidden)
  const isSubMenu =
    item.alwaysShow || showingChildren.length >= 2 || (showingChildren.length === 1 && !!showingChildren[0].children)
  if (!isSubMenu) return
  acc.push(resolveIndex(item.path, basePath))
  for (const child of showingChildren) {
    collectSubMenu(child, resolveIndex(child.path, basePath), acc)
  }
}
const allSubMenuIndexes = computed(() => {
  const acc = []
  for (const sidebarRoute of sidebarRouters.value) {
    collectSubMenu(sidebarRoute, sidebarRoute.path, acc)
  }
  return acc
})

// default-openeds 仅挂载时生效：展开全部用全部索引，否则用记住的索引
const defaultOpeneds = computed(() => (settingsStore.menuExpandAll ? allSubMenuIndexes.value : openedMenus.value))

// 配置变化或侧边栏路由组变化时强制重挂 el-menu，让 default-openeds 重新应用
// 用 path 列表而非 length: 顶部导航切到另一组同样数量的路由时也能重挂, 避免旧展开状态残留
const menuKey = computed(() => {
  const paths = sidebarRouters.value.map((sidebarRoute) => sidebarRoute.path).join(',')
  return `${settingsStore.menuExpandAll}_${settingsStore.menuUniqueOpened}_${paths}`
})
</script>

<style lang="scss" scoped>
.sidebar-version {
  padding: 8px 12px;
  color: var(--t-sidebar-logo-text, #909399);
  font-size: var(--admin-font-reference, 14px);
  text-align: center;
  opacity: 0.6;
  user-select: none;
  cursor: pointer;
}
.sidebar-build-time {
  margin-top: 2px;
  font-size: calc(var(--admin-font-reference, 14px) - 2px);
  opacity: 0.85;
}
</style>

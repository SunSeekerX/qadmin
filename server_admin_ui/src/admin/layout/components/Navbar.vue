<template>
  <div class="navbar">
    <hamburger
      id="hamburger-container"
      :is-active="appStore.sidebar.opened"
      class="hamburger-container"
      @toggleClick="toggleSideBar"
    />
    <breadcrumb
      id="breadcrumb-container"
      class="breadcrumb-container"
      :class="{ 'with-tags': tagsInline }"
      v-if="!settingsStore.topNav"
    />
    <template v-if="tagsInline">
      <span class="navbar-divider shrink-0 w-px h-4 bg-[var(--t-border)]" />
      <tags-view inline />
    </template>
    <top-nav id="topmenu-container" class="topmenu-container" v-if="settingsStore.topNav" />

    <div class="right-menu">
      <template v-if="appStore.device !== 'mobile'">
        <header-search id="header-search" class="right-menu-item" />

        <screenfull id="screenfull" class="right-menu-item hover-effect" />

        <el-tooltip content="布局大小" effect="dark" placement="bottom">
          <size-select id="size-select" class="right-menu-item hover-effect" />
        </el-tooltip>
        <el-tooltip content="基准字号" effect="dark" placement="bottom">
          <font-size-select class="right-menu-item hover-effect" />
        </el-tooltip>
      </template>

      <!-- 后端切换：移动端也常驻 -->
      <backend-switcher class="right-menu-item hover-effect" />

      <!-- 暗色切换：桌面端图标，移动端收进头像菜单 -->
      <div class="right-menu-item hover-effect" v-if="appStore.device !== 'mobile'" @click="toggleDark()">
        <i v-if="isDark" class="i-lucide-sun" />
        <i v-else class="i-lucide-moon" />
      </div>

      <button v-if="appStore.device !== 'mobile'" type="button" class="right-menu-item hover-effect flex items-center leading-none border-0 bg-transparent cursor-pointer" title="站内信" @click="notifyVisible = true">
            <el-badge :value="unreadCount" :hidden="unreadCount === 0" :max="99">
              <el-icon :style="{ fontSize: 'var(--admin-navbar-icon-size)' }"><Bell /></el-icon>
            </el-badge>
      </button>
      <el-dialog v-model="notifyVisible" title="站内信" width="min(720px, calc(100vw - 32px))" align-center append-to-body @open="loadRecent">
        <div class="flex items-center justify-between mb-2">
          <span class="text-sm font-medium">站内信</span>
          <el-button v-if="unreadCount > 0" link type="primary" @click="handleReadAll">全部已读</el-button>
        </div>
        <div v-if="!recentList.length" class="py-5 text-center text-sm text-t-muted select-none">暂无消息</div>
        <div v-else class="max-h-[60dvh] overflow-auto">
          <div
            v-for="m in recentList"
            :key="m.id"
            class="py-2 border-b text-sm leading-5"
            :class="m.readStatus === '0' ? 'text-t' : 'text-t-muted'"
          >
            {{ m.templateContent }}
          </div>
        </div>
        <div class="mt-2 text-center">
          <el-button link type="primary" @click="goNotify">查看全部</el-button>
        </div>
      </el-dialog>
      <!-- 桌面端：租户下拉选择 -->
      <div class="flex items-center mx-2" v-if="tenantEnable && isSuperAdmin && appStore.device !== 'mobile'">
        <el-select v-model="currentTenantId" class="field-w-[130px]" placeholder="切换租户" @change="handleTenantSwitch">
          <el-option v-for="item in tenantOptions" :key="item.tenantId" :label="item.name" :value="item.tenantId" />
        </el-select>
      </div>
      <!-- 移动端：租户改窄图标触发，省空间 -->
      <el-dropdown
        v-if="tenantEnable && isSuperAdmin && appStore.device === 'mobile'"
        trigger="click"
        class="right-menu-item hover-effect"
        @command="handleTenantSwitch"
      >
        <div class="flex items-center h-full" style="cursor: pointer">
          <Icon icon="lucide:building-2" />
        </div>
        <template #dropdown>
          <el-dropdown-menu>
            <el-dropdown-item
              v-for="item in tenantOptions"
              :key="item.tenantId"
              :command="item.tenantId"
              :disabled="Number(item.tenantId) === Number(currentTenantId)"
            >
              {{ item.name }}
            </el-dropdown-item>
          </el-dropdown-menu>
        </template>
      </el-dropdown>
      <div class="avatar-container">
        <el-dropdown @command="handleCommand" class="right-menu-item hover-effect" trigger="click">
          <div class="avatar-wrapper flex items-center">
            <img :src="userStore.avatar || logoImg" class="user-avatar" />
            <span
              v-if="appStore.device !== 'mobile'"
              class="avatar-name text-sm whitespace-nowrap text-[var(--el-text-color-primary)]"
              >{{ userStore.name }}</span
            >
            <el-icon><caret-bottom /></el-icon>
          </div>
          <template #dropdown>
            <el-dropdown-menu>
              <router-link to="/admin/user/profile">
                <el-dropdown-item>个人中心</el-dropdown-item>
              </router-link>

              <!-- 移动端：顶栏放不下的一键工具收纳到这里 -->
              <template v-if="appStore.device === 'mobile'">
                <el-dropdown-item divided command="toggleDark">{{ isDark ? '切换亮色' : '切换暗色' }}</el-dropdown-item>
                <el-dropdown-item command="fullscreen">{{ isFullscreen ? '退出全屏' : '全屏' }}</el-dropdown-item>
                <el-dropdown-item command="notify">
                  站内信
                  <el-badge v-if="unreadCount > 0" :value="unreadCount" :max="99" class="ml-2" />
                </el-dropdown-item>
                <el-dropdown-item command="size:small" :disabled="appStore.size === 'small'">布局：紧凑</el-dropdown-item>
                <el-dropdown-item command="size:default" :disabled="appStore.size === 'default'">布局：标准</el-dropdown-item>
                <el-dropdown-item command="size:large" :disabled="appStore.size === 'large'">布局：宽松</el-dropdown-item>
                <el-dropdown-item
                  v-for="fontSize in ADMIN_BASE_FONT_SIZES"
                  :key="`font-size-${fontSize}`"
                  :command="`font-size:${fontSize}`"
                  :disabled="appStore.baseFontSize === fontSize"
                >
                  字号：{{ fontSize }}px
                </el-dropdown-item>
                <el-dropdown-item
                  v-for="option in ADMIN_FONT_FAMILY_OPTIONS"
                  :key="`font-family-${option.value}`"
                  :command="`font-family:${option.value}`"
                  :disabled="settingsStore.fontFamily === option.value"
                >
                  字体：{{ option.label }}
                </el-dropdown-item>
              </template>

              <el-dropdown-item divided command="setLayout" v-if="settingsStore.showSettings">
                <span>布局设置</span>
              </el-dropdown-item>
              <el-dropdown-item divided command="logout">
                <span>退出登录</span>
              </el-dropdown-item>
            </el-dropdown-menu>
          </template>
        </el-dropdown>
      </div>
    </div>
  </div>
</template>

<script setup>
import { ElMessageBox } from 'element-plus'
import { useFullscreen } from '@vueuse/core'

import Breadcrumb from '@/admin/components/Breadcrumb/index.vue'
import TopNav from '@/admin/components/TopNav/index.vue'
import Hamburger from '@/admin/components/Hamburger/index.vue'
import Screenfull from '@/admin/components/Screenfull/index.vue'
import SizeSelect from '@/admin/components/SizeSelect/index.vue'
import FontSizeSelect from '@/admin/components/FontSizeSelect/index.vue'
import HeaderSearch from '@/admin/components/HeaderSearch/index.vue'
import BackendSwitcher from '@/admin/components/BackendSwitcher/index.vue'
import logoImg from '@/admin/assets/logo/logo.webp'
import useAppStore from '@/admin/store/modules/app.js'
import useUserStore from '@/admin/store/modules/user.js'
import useSettingsStore from '@/admin/store/modules/settings.js'
import TagsView from './TagsView/index.vue'
import { isDark, toggleDark } from '@/admin/libs/dark_mode.js'
import { getTenantSimpleList } from '@/admin/libs/http_api.js'
import { myNotifyList, notifyUnreadCount, readAllNotify } from '@/admin/libs/http_api.js'
import { connectWebsocket, isWsConnected, onWsEvent, onWsStatusChange } from '@/admin/libs/websocket.js'
import { createRealtimeUpdater } from '@/shared/libs/realtime_flash.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'
import { env } from '@/shared/libs/env.js'
import { ADMIN_BASE_FONT_SIZES, ADMIN_FONT_FAMILY_OPTIONS } from '@/admin/libs/font_settings.js'

const appStore = useAppStore()
const userStore = useUserStore()
const settingsStore = useSettingsStore()
const router = useRouter()
const tagsInline = computed(() => settingsStore.tagsViewPlacement === 'inline')

// 站内信未读提醒：优先 WS 推送，WS 未连通时降级为 60s 轮询 + 下拉看最近 5 条
const unreadCount = ref(0)
const notifyVisible = ref(false)
const recentList = ref([])
let notifyTimer = null
let loadingUnread = false
const updateUnread = createRealtimeUpdater()

function loadUnread() {
  if (loadingUnread) return
  loadingUnread = true
  notifyUnreadCount()
    .then((res) => {
      updateUnread(() => { unreadCount.value = res.data || 0 })
    })
    .finally(() => {
      loadingUnread = false
    })
}

function syncNotifyPolling(connected) {
  if (connected) {
    if (notifyTimer) {
      clearInterval(notifyTimer)
      notifyTimer = null
    }
    return
  }
  if (!notifyTimer) {
    notifyTimer = setInterval(loadUnread, 60000)
  }
}

function loadRecent() {
  myNotifyList({ pageNum: 1, pageSize: 5 }).then((res) => {
    recentList.value = res.data.rows || []
  })
}

function handleReadAll() {
  readAllNotify().then(() => {
    loadUnread()
    loadRecent()
  })
}

function goNotify() {
  notifyVisible.value = false
  router.push('/admin/system/notify-message')
}

let offWsNotify = null
let offWsStatus = null

onMounted(() => {
  loadUnread()
  // WebSocket 实时推送：仅在 WS 未连通或后端不支持 WS 时降级启用 60s 轮询
  offWsStatus = onWsStatusChange(syncNotifyPolling)
  syncNotifyPolling(isWsConnected())
  connectWebsocket()
  offWsNotify = onWsEvent('notify', () => {
    loadUnread()
    loadRecent()
  })
})

onBeforeUnmount(() => {
  if (notifyTimer) {
    clearInterval(notifyTimer)
    notifyTimer = null
  }
  if (offWsNotify) offWsNotify()
  if (offWsStatus) offWsStatus()
})

// 超管租户切换（仅 admin 且多租户开启时显示）：切到目标租户后整页重载，使后续请求都带该 tenant-id
const tenantEnable = env.tenantEnable
const isSuperAdmin = computed(() => Array.isArray(userStore.roles) && userStore.roles.includes('admin'))
const tenantOptions = ref([])
const currentTenantId = ref(storage.get(SysKeys.tenantId, 0))

function loadTenantOptions() {
  getTenantSimpleList().then((res) => {
    tenantOptions.value = res.data || []
  })
}

function handleTenantSwitch(tenantId) {
  storage.set(SysKeys.tenantId, tenantId)
  location.reload()
}

watch(isSuperAdmin, (val) => {
  if (tenantEnable && val) loadTenantOptions()
}, { immediate: true })

function toggleSideBar() {
  appStore.toggleSideBar()
}

// 移动端顶栏放不下的工具收纳进头像下拉菜单
const { isFullscreen, toggle: toggleFullscreen } = useFullscreen()

// main.js 的 app.use(ElementPlus, computed) 响应式读 appStore.size, 改完即时重渲染, 不刷新页面
const setSize = (size) => appStore.setSize(size)

function handleCommand(command) {
  // 个人中心等未传 command 的项点击会回传 undefined，先挡掉非字符串，避免 startsWith 抛错
  if (typeof command !== 'string') return
  if (command.startsWith('size:')) return setSize(command.slice(5))
  if (command.startsWith('font-size:')) return appStore.setBaseFontSize(Number(command.slice(10)))
  if (command.startsWith('font-family:')) return settingsStore.changeSetting({ key: 'fontFamily', value: command.slice(12) })
  switch (command) {
    case 'setLayout':
      setLayout()
      break
    case 'logout':
      logout()
      break
    case 'toggleDark':
      toggleDark()
      break
    case 'fullscreen':
      toggleFullscreen()
      break
    case 'notify':
      notifyVisible.value = true
      break
    default:
      break
  }
}

function logout() {
  ElMessageBox.confirm('确定注销并退出系统吗？', '提示', {
    confirmButtonText: '确定',
    cancelButtonText: '取消',
    type: 'warning',
  })
    .then(() => {
      userStore.logOut().then(() => {
        location.href = '/admin/dashboard'
      })
    })
    .catch(() => {})
}

const emits = defineEmits(['setLayout'])
function setLayout() {
  emits('setLayout')
}
</script>

<style lang="scss" scoped>
.navbar {
  position: relative;
  display: flex;
  align-items: center;
  height: var(--t-navbar-height);
  overflow: hidden;
  background: var(--t-bg-surface);
  border-bottom: 1px solid var(--t-border);
  box-shadow: none;

  .hamburger-container {
    display: inline-flex;
    align-items: center;
    justify-content: center;
    flex-shrink: 0;
    height: 100%;
    padding-inline: var(--admin-navbar-hamburger-padding);
    transition: background var(--t-transition-fast) ease;
    cursor: pointer;
    -webkit-tap-highlight-color: transparent;

    &:hover {
      background: var(--t-bg-hover);
    }
  }

  .navbar-divider {
    margin-inline: var(--admin-navbar-item-padding);
  }

  .breadcrumb-container {
    flex: 1;
    min-width: 0;
    overflow-x: auto;
    overflow-y: hidden;
    white-space: nowrap;
    scrollbar-width: none;

    &::-webkit-scrollbar {
      display: none;
    }

    // [人工决策-2026-09-26 15:03:03] 标签栏在面包屑右侧时面包屑定宽 320px(窄屏不超 40%)，切页标签起点不动，超长横滚到最深一级
    // 宽度只由 flex-basis 决定不看内容；空间不足时与标签栏(同为 320px basis)等比收缩，不挤掉右侧菜单
    // position: relative 让 breadcrumb-leave-active 的绝对定位项被本容器裁剪，不在切页动画时盖住标签
    &.with-tags {
      position: relative;
      flex: 0 1 320px;
      max-width: 40%;
    }
  }

  .topmenu-container {
    position: absolute;
    left: calc(var(--admin-navbar-hamburger-padding) * 2 + var(--admin-navbar-hamburger-icon-size));
  }

  .errLog-container {
    display: inline-block;
    vertical-align: top;
  }

  .right-menu {
    flex-shrink: 0;
    display: flex;
    height: 100%;
    margin-left: auto;
    line-height: var(--t-navbar-height);

    &:focus {
      outline: none;
    }

    .right-menu-item {
      display: inline-flex;
      align-items: center;
      justify-content: center;
      height: 100%;
      padding: 0 var(--admin-navbar-item-padding);
      color: var(--t-text-secondary);
      font-size: var(--admin-navbar-icon-size);
      vertical-align: text-bottom;

      &.hover-effect {
        transition: background var(--t-transition-fast) ease;
        cursor: pointer;
        border-radius: var(--t-radius);

        &:hover {
          background: var(--t-bg-hover);
        }
      }
    }

    .avatar-container {
      margin-right: var(--admin-navbar-edge-gap);

      .avatar-wrapper {
        position: relative;

        .user-avatar {
          width: var(--admin-navbar-avatar-size);
          height: var(--admin-navbar-avatar-size);
          border-radius: var(--t-radius);
          cursor: pointer;
        }

        .avatar-name {
          margin-left: var(--admin-navbar-item-padding);
        }

        i {
          margin-left: 4px;
          font-size: var(--admin-font-reference);
          cursor: pointer;
        }
      }
    }
  }
}
</style>

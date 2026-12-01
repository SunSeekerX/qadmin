<template>
  <el-drawer v-model="showSettings" :withHeader="false" direction="rtl" size="min(440px, 100vw)">
    <div class="mb-4">
      <h2 class="text-lg font-bold text-[var(--admin-text-primary)] mb-2">布局设置</h2>
      <p class="text-sm leading-normal text-[var(--admin-text-secondary)]">以下配置仅保存在当前浏览器本地，清除缓存或更换浏览器后会恢复默认</p>
    </div>

    <h3 class="text-sm font-bold text-[var(--admin-text-primary)] mb-3">主题预设</h3>
    <div class="theme-picker">
      <div
        v-for="(preset, key) in THEME_PRESETS"
        :key="key"
        class="theme-card"
        :class="{ active: dataTheme === key }"
        @click="handleThemeChange(key)"
      >
        <div class="theme-preview">
          <div class="preview-sidebar" :style="{ background: preset.preview.sidebar }" />
          <div class="preview-main" :style="{ background: preset.preview.page }">
            <div class="preview-accent" :style="{ background: preset.preview.accent }" />
          </div>
        </div>
        <span class="theme-label">{{ preset.label }}</span>
      </div>
    </div>

    <el-divider />

    <h3 class="text-sm font-bold text-[var(--admin-text-primary)] mb-3">系统布局配置</h3>

    <DisplaySettings />

    <div class="drawer-item flex flex-wrap items-center justify-between gap-2">
      <span>菜单行高</span>
      <div class="flex flex-wrap items-center gap-2">
        <el-segmented v-model="menuItemHeight" :options="MENU_ITEM_HEIGHT.presets" aria-label="菜单行高预设" />
        <el-input-number
          v-model="menuItemHeight"
          :min="MENU_ITEM_HEIGHT.min"
          :step="2"
          :precision="0"
          controls-position="right"
          class="field-w-28"
          aria-label="菜单行高"
        />
        <span>px</span>
      </div>
    </div>
    <p class="text-xs text-t-muted mb-4">所有主题的侧栏和浮层菜单通用, 默认 38px, 调整后立即生效。</p>

    <div class="drawer-item">
      <span>开启 TopNav</span>
      <span class="comp-style">
        <el-switch v-model="topNav" class="drawer-switch" />
      </span>
    </div>

    <div class="drawer-item">
      <span>Tags-Views 位置</span>
    </div>
    <el-segmented v-model="tagsViewMode" :options="TAGS_VIEW_MODE_OPTIONS" block class="tags-mode-segmented" />
    <p class="text-sm text-t-muted mt-2 mb-2">开启 TopNav 或移动端时，面包屑右侧自动显示为独立一行</p>

    <div class="drawer-item">
      <span>固定 Header</span>
      <span class="comp-style">
        <el-switch v-model="fixedHeader" class="drawer-switch" />
      </span>
    </div>

    <div class="drawer-item">
      <span>显示 Logo</span>
      <span class="comp-style">
        <el-switch v-model="sidebarLogo" class="drawer-switch" />
      </span>
    </div>

    <div class="drawer-item">
      <span>动态标题</span>
      <span class="comp-style">
        <el-switch v-model="dynamicTitle" class="drawer-switch" />
      </span>
    </div>

    <div class="drawer-item">
      <span>菜单手风琴模式</span>
      <span class="comp-style">
        <el-switch v-model="menuUniqueOpened" class="drawer-switch" />
      </span>
    </div>

    <div class="drawer-item">
      <span>默认展开全部菜单</span>
      <span class="comp-style">
        <el-switch v-model="menuExpandAll" class="drawer-switch" />
      </span>
    </div>

    <el-divider />

    <el-button type="primary" plain icon="DocumentAdd" @click="saveSetting">保存配置</el-button>
    <el-button plain icon="Refresh" @click="resetSetting">重置配置</el-button>
  </el-drawer>
</template>

<script setup>
import { useDynamicTitle } from '@/admin/libs/dynamic_title.js'
import DisplaySettings from '@/admin/components/display_settings.vue'
import { TAGS_VIEW_MODE_OPTIONS, MENU_ITEM_HEIGHT } from '@/admin/settings.js'
import useAppStore from '@/admin/store/modules/app.js'
import useSettingsStore from '@/admin/store/modules/settings.js'
import usePermissionStore from '@/admin/store/modules/permission.js'
import { isDark } from '@/admin/libs/dark_mode.js'
import { applyTheme, THEME_PRESETS } from '@/admin/libs/theme_tokens.js'
import * as modal from '@/admin/libs/modal.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'

const appStore = useAppStore()
const settingsStore = useSettingsStore()
const permissionStore = usePermissionStore()
const showSettings = ref(false)
const dataTheme = ref(settingsStore.dataTheme)
const storeSettings = computed(() => settingsStore)
const menuItemHeight = computed({
  get: () => settingsStore.menuItemHeight,
  set: (value) => settingsStore.changeSetting({ key: 'menuItemHeight', value }),
})

/** 是否需要topnav */
const topNav = computed({
  get: () => storeSettings.value.topNav,
  set: (val) => {
    settingsStore.changeSetting({ key: 'topNav', value: val })
    if (!val) {
      appStore.toggleSideBarHide(false)
      permissionStore.setSidebarRouters(permissionStore.defaultRoutes)
    }
  },
})
/** tagsView 位置: 关闭 / 面包屑右侧 / 独立一行 */
const tagsViewMode = computed({
  get: () => storeSettings.value.tagsViewMode,
  set: (val) => {
    settingsStore.changeSetting({ key: 'tagsViewMode', value: val })
  },
})
/**是否需要固定头部 */
const fixedHeader = computed({
  get: () => storeSettings.value.fixedHeader,
  set: (val) => {
    settingsStore.changeSetting({ key: 'fixedHeader', value: val })
  },
})
/**是否需要侧边栏的logo */
const sidebarLogo = computed({
  get: () => storeSettings.value.sidebarLogo,
  set: (val) => {
    settingsStore.changeSetting({ key: 'sidebarLogo', value: val })
  },
})
/**是否需要侧边栏的动态网页的title */
const dynamicTitle = computed({
  get: () => storeSettings.value.dynamicTitle,
  set: (val) => {
    settingsStore.changeSetting({ key: 'dynamicTitle', value: val })
    // 动态设置网页标题
    useDynamicTitle()
  },
})
// 菜单手风琴模式：同一时间只展开一个子菜单，与"展开全部"语义互斥，开启时关掉展开全部
const menuUniqueOpened = computed({
  get: () => storeSettings.value.menuUniqueOpened,
  set: (val) => {
    settingsStore.changeSetting({ key: 'menuUniqueOpened', value: val })
    if (val) settingsStore.changeSetting({ key: 'menuExpandAll', value: false })
  },
})
// 默认展开全部菜单，与手风琴互斥，开启时关掉手风琴
const menuExpandAll = computed({
  get: () => storeSettings.value.menuExpandAll,
  set: (val) => {
    settingsStore.changeSetting({ key: 'menuExpandAll', value: val })
    if (val) settingsStore.changeSetting({ key: 'menuUniqueOpened', value: false })
  },
})

const handleThemeChange = (key) => {
  dataTheme.value = key
  settingsStore.changeSetting({ key: 'dataTheme', value: key })
  applyTheme(key, isDark.value)
}
function saveSetting() {
  modal.loading('正在保存到本地，请稍候...')
  setTimeout(() => modal.closeLoading(), 1000)
}
function resetSetting() {
  modal.loading('正在清除设置缓存并刷新，请稍候...')
  storage.remove(SysKeys.layoutSetting)
  storage.remove(SysKeys.baseFontSize)
  localStorage.removeItem('admin-dark-mode')
  // 侧边栏展开记忆单独存放, 重置时一并清掉(见 Sidebar/index.vue OPENED_KEY)
  storage.remove(SysKeys.sidebarOpened)
  setTimeout(() => window.location.reload(), 1000)
}
function openSetting() {
  showSettings.value = true
}

defineExpose({
  openSetting,
})
</script>

<style lang="scss" scoped>
.theme-picker {
  display: grid;
  grid-template-columns: repeat(3, 1fr);
  gap: 10px;
  margin-bottom: 20px;

  .theme-card {
    display: flex;
    flex-direction: column;
    align-items: center;
    gap: 6px;
    padding: 8px;
    border: 2px solid var(--t-border);
    border-radius: var(--t-radius-md);
    cursor: pointer;
    transition: all var(--t-transition-fast) ease;

    &:hover {
      border-color: var(--t-text-muted);
    }

    &.active {
      border-color: var(--t-color-primary);
    }

    .theme-preview {
      display: flex;
      width: 100%;
      height: 48px;
      border-radius: var(--t-radius-sm);
      overflow: hidden;

      .preview-sidebar {
        width: 30%;
        height: 100%;
      }

      .preview-main {
        flex: 1;
        height: 100%;
        display: flex;
        align-items: center;
        justify-content: center;

        .preview-accent {
          width: 24px;
          height: 8px;
          border-radius: 4px;
        }
      }
    }

    .theme-label {
      font-size: var(--admin-font-reference, 14px);
      color: var(--t-text-secondary);
    }
  }
}

// 默认等分会在放大挡位截断「面包屑右侧」, 改为按文字宽度分配后均分剩余
.tags-mode-segmented :deep(.el-segmented__item) {
  flex: 1 0 auto;
}

.drawer-item {
  padding: 12px 0;
  color: var(--admin-text-secondary);
  font-size: var(--admin-font-reference, 14px);

  .comp-style {
    margin: -3px 8px 0 0;
    float: right;
  }
}
</style>

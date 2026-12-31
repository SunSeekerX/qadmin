import defaultSettings, { TAGS_VIEW_MODE_OPTIONS, normalizeMenuItemHeight } from '@/admin/settings.js'
import useAppStore from '@/admin/store/modules/app.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'
import { DEFAULT_ADMIN_FONT_FAMILY, normalizeAdminFontFamily } from '@/admin/libs/font_settings.js'

const { dataTheme, sideTheme, showSettings, topNav, tagsViewMode, fontFamily, fixedHeader, sidebarLogo, dynamicTitle, menuUniqueOpened, menuExpandAll } =
  defaultSettings

const storageSetting = storage.get(SysKeys.layoutSetting, {})

// 手风琴与展开全部语义互斥，读入存量配置时归一化：展开全部优先，命中则强制关掉手风琴，避免脏状态被持久化回写
const storedExpandAll = storageSetting.menuExpandAll === undefined ? menuExpandAll : storageSetting.menuExpandAll
const storedUniqueOpened = storageSetting.menuUniqueOpened === undefined ? menuUniqueOpened : storageSetting.menuUniqueOpened
const normalizedUniqueOpened = storedExpandAll ? false : storedUniqueOpened
// [人工决策-2026-09-26 14:45:06] 本地存储只认合法的 tagsViewMode，缺失或非法（含旧布尔 tagsView）一律取默认
const storedTagsViewMode = TAGS_VIEW_MODE_OPTIONS.some((option) => option.value === storageSetting.tagsViewMode)
  ? storageSetting.tagsViewMode
  : tagsViewMode

const useSettingsStore = defineStore('settings', {
  state: () => ({
    title: '',
    dataTheme: storageSetting.dataTheme || dataTheme,
    sideTheme: storageSetting.sideTheme || sideTheme,
    showSettings: showSettings,
    topNav: storageSetting.topNav === undefined ? topNav : storageSetting.topNav,
    tagsViewMode: storedTagsViewMode,
    fontFamily: normalizeAdminFontFamily(storageSetting.fontFamily || fontFamily || DEFAULT_ADMIN_FONT_FAMILY),
    fixedHeader: storageSetting.fixedHeader === undefined ? fixedHeader : storageSetting.fixedHeader,
    sidebarLogo: storageSetting.sidebarLogo === undefined ? sidebarLogo : storageSetting.sidebarLogo,
    dynamicTitle: storageSetting.dynamicTitle === undefined ? dynamicTitle : storageSetting.dynamicTitle,
    menuUniqueOpened: normalizedUniqueOpened,
    menuExpandAll: storedExpandAll,
    menuItemHeight: normalizeMenuItemHeight(storageSetting.menuItemHeight),
  }),
  getters: {
    // [人工决策-2026-09-26 14:45:06] TopNav 占用面包屑位置或移动端时，面包屑右侧自动回落为独立一行，设置值不变
    tagsViewPlacement() {
      if (this.tagsViewMode !== 'inline') return this.tagsViewMode
      return this.topNav || useAppStore().device === 'mobile' ? 'row' : 'inline'
    },
  },
  actions: {
    // 修改布局设置（自动持久化到 localStorage，主题/开关切换即时生效）
    changeSetting(data) {
      const { key, value } = data
      if (Reflect.has(this, key)) {
        this[key] = key === 'menuItemHeight' ? normalizeMenuItemHeight(value) : value
      }
      const layoutSetting = {
        dataTheme: this.dataTheme,
        sideTheme: this.sideTheme,
        topNav: this.topNav,
        tagsViewMode: this.tagsViewMode,
        fontFamily: this.fontFamily,
        fixedHeader: this.fixedHeader,
        sidebarLogo: this.sidebarLogo,
        dynamicTitle: this.dynamicTitle,
        menuUniqueOpened: this.menuUniqueOpened,
        menuExpandAll: this.menuExpandAll,
        menuItemHeight: this.menuItemHeight,
      }
      storage.set(SysKeys.layoutSetting, layoutSetting)
    },
    // 设置网页标题（逻辑与 utils/dynamicTitle.js 一致，内联避免 store→utils 反向依赖形成循环）
    setTitle(title) {
      this.title = title
      document.title = this.dynamicTitle ? this.title + ' - ' + defaultSettings.title : defaultSettings.title
    },
  },
})

export default useSettingsStore

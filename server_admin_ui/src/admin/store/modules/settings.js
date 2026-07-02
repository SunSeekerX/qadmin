import defaultSettings from '@/admin/settings.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'

const { sideTheme, showSettings, topNav, tagsView, fixedHeader, sidebarLogo, dynamicTitle, menuUniqueOpened, menuExpandAll } =
  defaultSettings

const storageSetting = storage.get(SysKeys.layoutSetting, {})

// 手风琴与展开全部语义互斥，读入存量配置时归一化：展开全部优先，命中则强制关掉手风琴，避免脏状态被持久化回写
const storedExpandAll = storageSetting.menuExpandAll === undefined ? menuExpandAll : storageSetting.menuExpandAll
const storedUniqueOpened = storageSetting.menuUniqueOpened === undefined ? menuUniqueOpened : storageSetting.menuUniqueOpened
const normalizedUniqueOpened = storedExpandAll ? false : storedUniqueOpened

const useSettingsStore = defineStore('settings', {
  state: () => ({
    title: '',
    dataTheme: storageSetting.dataTheme || 'slate',
    sideTheme: storageSetting.sideTheme || sideTheme,
    showSettings: showSettings,
    topNav: storageSetting.topNav === undefined ? topNav : storageSetting.topNav,
    tagsView: storageSetting.tagsView === undefined ? tagsView : storageSetting.tagsView,
    fixedHeader: storageSetting.fixedHeader === undefined ? fixedHeader : storageSetting.fixedHeader,
    sidebarLogo: storageSetting.sidebarLogo === undefined ? sidebarLogo : storageSetting.sidebarLogo,
    dynamicTitle: storageSetting.dynamicTitle === undefined ? dynamicTitle : storageSetting.dynamicTitle,
    menuUniqueOpened: normalizedUniqueOpened,
    menuExpandAll: storedExpandAll,
  }),
  actions: {
    // 修改布局设置（自动持久化到 localStorage，主题/开关切换即时生效）
    changeSetting(data) {
      const { key, value } = data
      if (Reflect.has(this, key)) {
        this[key] = value
      }
      const layoutSetting = {
        dataTheme: this.dataTheme,
        sideTheme: this.sideTheme,
        topNav: this.topNav,
        tagsView: this.tagsView,
        fixedHeader: this.fixedHeader,
        sidebarLogo: this.sidebarLogo,
        dynamicTitle: this.dynamicTitle,
        menuUniqueOpened: this.menuUniqueOpened,
        menuExpandAll: this.menuExpandAll,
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

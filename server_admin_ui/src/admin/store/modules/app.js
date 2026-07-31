import { storage, SysKeys } from '@/shared/libs/storage/index.js'

const useAppStore = defineStore('app', {
  state: () => ({
    sidebar: {
      opened: storage.get(SysKeys.sidebarStatus, true),
      withoutAnimation: false,
      hide: false,
    },
    device: 'desktop',
    // 组件尺寸: main.js 的 app.use(ElementPlus, computed) 读它驱动全站 EP 组件与函数式弹层, 见该处注释
    size: storage.get(SysKeys.size, 'small'),
  }),
  actions: {
    toggleSideBar(withoutAnimation) {
      if (this.sidebar.hide) {
        return false
      }
      this.sidebar.opened = !this.sidebar.opened
      this.sidebar.withoutAnimation = withoutAnimation
      storage.set(SysKeys.sidebarStatus, this.sidebar.opened)
    },
    closeSideBar({ withoutAnimation }) {
      storage.set(SysKeys.sidebarStatus, false)
      this.sidebar.opened = false
      this.sidebar.withoutAnimation = withoutAnimation
    },
    toggleDevice(device) {
      this.device = device
    },
    setSize(size) {
      this.size = size
      storage.set(SysKeys.size, size)
    },
    toggleSideBarHide(status) {
      this.sidebar.hide = status
    },
  },
})

export default useAppStore

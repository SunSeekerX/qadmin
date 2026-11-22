import NProgress from 'nprogress'
import 'nprogress/nprogress.css'

import { getToken } from '@/admin/libs/auth.js'
import { isHttp } from '@/admin/libs/validate.js'
import { loadPaginationPref } from '@/admin/libs/page_pref.js'
import useUserStore from '@/admin/store/modules/user.js'
import useSettingsStore from '@/admin/store/modules/settings.js'
import usePermissionStore from '@/admin/store/modules/permission.js'
import router from './router/index.js'

NProgress.configure({ showSpinner: false })

const whiteList = ['/admin/login', '/admin/register']

export const installPermissions = () => {
router.beforeEach(async (to) => {
  NProgress.start()
  if (getToken()) {
    to.meta.title && useSettingsStore().setTitle(to.meta.title)
    // has token
    if (to.path === '/admin/login') {
      NProgress.done()
      return { path: '/admin/dashboard' }
    }
    if (useUserStore().roles.length !== 0) {
      return true
    }
    const userInfo = await useUserStore().getInfo()
    if (!userInfo) {
      await useUserStore().logOut()
      return { path: '/admin/login', query: { redirect: to.fullPath } }
    }
    await loadPaginationPref()
    const accessRoutes = await usePermissionStore().generateRoutes()
    accessRoutes.forEach((route) => {
      if (!isHttp(route.path)) {
        router.addRoute(route)
      }
    })
    return { ...to, replace: true }
  }
  // 没有token
  if (whiteList.indexOf(to.path) !== -1) {
    // 在免登录白名单，直接进入
    return true
  }
  // 否则全部重定向到登录页
  NProgress.done()
  return `/admin/login?redirect=${to.fullPath}`
})

router.afterEach(() => {
  NProgress.done()
})
}

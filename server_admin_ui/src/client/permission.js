import NProgress from 'nprogress'
import 'nprogress/nprogress.css'

import router from './router.js'

NProgress.configure({ showSpinner: false })

// client 入口只承载对外业务, 不做管理后台认证(各对外页将来自带认证)
export const installPermissions = () => {
router.beforeEach(() => {
  NProgress.start()
})

router.afterEach(() => NProgress.done())
}

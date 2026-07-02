import { login, logout, getInfo } from '@/admin/libs/http_api.js'
import { getToken, setToken, removeToken } from '@/admin/libs/auth.js'
import { setReloginHandler } from '@/admin/libs/request.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'
import { disconnectWebsocket } from '@/admin/libs/websocket.js'
import { isExternal } from '@/admin/libs/validate.js'
import { getBaseApi } from '@/shared/libs/backend_config.js'
import defAva from '@/admin/assets/logo/logo.webp'

function resolveAssetUrl(url) {
  if (!url) return defAva
  return url.startsWith('/upload/') || isExternal(url) ? url : getBaseApi() + url
}

const useUserStore = defineStore('user', {
  state: () => ({
    token: getToken(),
    name: '',
    avatar: '',
    roles: [],
    permissions: [],
  }),
  actions: {
    async login(userInfo) {
      const username = userInfo.username.trim()
      const password = userInfo.password
      const code = userInfo.code
      const uuid = userInfo.uuid
      const tenantId = userInfo.tenantId
      if (tenantId !== undefined && tenantId !== null && tenantId !== '') {
        storage.set(SysKeys.tenantId, tenantId)
      }
      const res = await login(username, password, code, uuid, tenantId)
      if (!res) return false
      // 信封差异：NestJS 平铺在顶层，Go/Rust 包在 data 里
      const body = res.data ?? res
      setToken(body.token)
      this.token = body.token
      return true
    },
    async getInfo() {
      const res = await getInfo()
      if (!res) return null
      // 信封差异：NestJS 平铺在顶层，Go/Rust 包在 data 里
      const body = res.data ?? res
      const user = body.user
      const avatar = user.avatar == '' || user.avatar == null ? defAva : resolveAssetUrl(user.avatar)
      if (body.roles && body.roles.length > 0) {
        this.roles = body.roles
        this.permissions = body.permissions
      } else {
        this.roles = ['ROLE_DEFAULT']
      }
      this.name = user.userName
      this.avatar = avatar
      return body
    },
    async logOut() {
      await logout(this.token)
      this.token = ''
      this.roles = []
      this.permissions = []
      removeToken()
      storage.remove(SysKeys.tenantId)
      disconnectWebsocket()
    },
  },
})

// 注入 401 登出回调（端口定义见 utils/request.js setReloginHandler）
setReloginHandler(() => useUserStore().logOut())

export default useUserStore

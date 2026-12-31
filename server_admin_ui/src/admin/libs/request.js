import { ElNotification, ElMessageBox, ElMessage, ElLoading } from 'element-plus'
import { saveAs } from 'file-saver'

import { createHttp } from '@/shared/libs/http.js'
import { getToken } from '@/admin/libs/auth.js'
import { noteSessionTouched } from '@/admin/libs/session_keepalive.js'
import { getBaseApi } from '@/shared/libs/backend_config.js'
import errorCode from '@/admin/libs/error_code.js'
import { tansParams, blobValidate } from '@/admin/libs/utils.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'

// 是否显示重新登录
export let isRelogin = { show: false }

// 401 登出处理器 — 由 store/modules/user.js 加载时通过 setReloginHandler 注入（传输层不感知 store，消除 request→store 循环依赖）
let reloginHandler = null
export const setReloginHandler = (handler) => {
  reloginHandler = handler
}

let downloadLoadingInstance

const triggerRelogin = (message) => {
  if (isRelogin.show) return
  isRelogin.show = true
  ElMessageBox.confirm(message || '登录状态已过期，您可以继续留在该页面，或者重新登录', '系统提示', {
    confirmButtonText: '重新登录',
    cancelButtonText: '取消',
    type: 'warning',
  })
    .then(() => {
      isRelogin.show = false
      reloginHandler().then(() => {
        const fullPath = window.location.pathname + window.location.search + window.location.hash
        location.href = fullPath.startsWith('/admin/login') ? '/admin/login' : '/admin/login?redirect=' + encodeURIComponent(fullPath)
      })
    })
    .catch(() => {
      isRelogin.show = false
    })
}

// tansParams 末尾带 &，去掉
const serializeParams = (params) => tansParams(params).slice(0, -1)

export const service = createHttp({
  // 函数形式：每次请求由 backend_config 实时求值，多后端切换无需刷新
  baseURL: getBaseApi,
  timeout: 10000,
  serializeParams,
  onRequest: (config, init, configFlags) => {
    // 注入 token（headers.isToken === false 时跳过）
    const token = configFlags.isToken !== false && getToken()
    if (token) {
      config._authToken = token
      init.headers['Authorization'] = 'Bearer ' + token
    }
    // 多租户：携带 tenant-id 头（登录时选择并存入 localStorage）
    const tenantId = storage.get(SysKeys.tenantId, null)
    if (tenantId) init.headers['tenant-id'] = tenantId
  },
  onResponse: (res, json, config) => {
    // silent: 不弹错误提示; returnErrorBody: 失败时返回错误体 { code, msg, data:null } 而非 null（需要错误码/消息的调用方用）
    const silent = config?.silent
    const errorReturn = config?.returnErrorBody ? json : null
    // 二进制/下载：错误交给 download 自行处理
    if (config?.responseType === 'blob' || config?.responseType === 'arraybuffer') {
      return res && res.ok ? json : Promise.reject(json)
    }
    // 网络异常 / 超时 / 主动取消（无 res）
    if (!res) {
      if (!silent && json.abortType !== 'abort') {
        const message = json.code === 408 ? '系统接口请求超时' : '后端接口连接异常'
        ElMessage({ message, type: 'error', duration: 5000 })
      }
      return errorReturn
    }
    // 会话过期（HTTP 401 或 业务 code 401）— triggerRelogin 弹重登录对话框接管 UX，调用方收到 null 走正常守卫
    if (res.status === 401 || json.code === 401) {
      if (!config.skipRelogin && (!config._authToken || config._authToken === getToken())) triggerRelogin(json?.msg)
      return errorReturn
    }
    // 非 2xx（403/404/500/503 等）
    if (!res.ok) {
      const msg = json.msg || errorCode[json.code] || `系统接口${res.status}异常`
      if (!silent) ElMessage({ message: msg, type: 'error', duration: 5000 })
      return errorReturn
    }
    // HTTP 2xx：按后端统一 { code, msg, data } 的业务码处理
    const code = json.code || 200
    const msg = json.msg || errorCode[code] || errorCode['default']
    if (code === 500) {
      if (!silent) ElMessage({ message: msg, type: 'error' })
      return errorReturn
    } else if (code === 601) {
      if (!silent) ElMessage({ message: msg, type: 'warning' })
      return errorReturn
    } else if (code !== 200) {
      if (!silent) ElNotification.error({ title: msg })
      return errorReturn
    }
    if (config._authToken && config._authToken === getToken()) noteSessionTouched(config._authToken)
    return json
  },
})

const request = (config) => service(config)

// 通用下载方法
export const download = (url, params, filename, config) => {
  downloadLoadingInstance = ElLoading.service({ text: '正在下载数据，请稍候', background: 'rgba(0, 0, 0, 0.7)' })
  return service({
    url,
    method: 'POST',
    data: tansParams(params),
    headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
    responseType: 'blob',
    ...config,
  })
    .then(async (data) => {
      const isBlob = blobValidate(data)
      if (isBlob) {
        saveAs(new Blob([data]), filename)
      } else {
        const resText = await data.text()
        const rspObj = JSON.parse(resText)
        // 后端按语言渲染的 msg 优先，本地 errorCode 仅作 code 兜底
        ElMessage.error(rspObj.msg || errorCode[rspObj.code] || errorCode['default'])
      }
      downloadLoadingInstance.close()
    })
    .catch((r) => {
      console.error(r)
      // r 可能是后端错误体 { code, msg, errCode }（非 2xx 下载）或网络异常，优先透出后端本地化 msg
      ElMessage.error(r?.msg || r?.message || '下载文件出现错误，请联系管理员！')
      downloadLoadingInstance.close()
    })
}

export default request

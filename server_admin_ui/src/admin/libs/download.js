import { ElMessage } from 'element-plus'
import { saveAs } from 'file-saver'

import { getToken } from '@/admin/libs/auth.js'
import errorCode from '@/admin/libs/error_code.js'
import { blobValidate } from '@/admin/libs/utils.js'
import { getBaseApi } from '@/shared/libs/backend_config.js'

// 基于原生 fetch 的 blob 下载：非 2xx 与 200-JSON 错误体均落入 blobValidate=false 分支交 printErrMsg
export const download = {
  async name(name, isDelete = true) {
    const url = getBaseApi() + '/common/download?fileName=' + encodeURIComponent(name) + '&delete=' + isDelete
    try {
      const res = await fetch(url, { headers: { Authorization: 'Bearer ' + getToken() } })
      const data = await res.blob()
      if (blobValidate(data)) {
        this.saveAs(new Blob([data]), decodeURIComponent(res.headers.get('download-filename') || ''))
      } else {
        this.printErrMsg(data)
      }
    } catch (err) {
      console.error(err)
      this.printErrMsg()
    }
  },
  async resource(resource) {
    const url = getBaseApi() + '/common/download/resource?resource=' + encodeURIComponent(resource)
    try {
      const res = await fetch(url, { headers: { Authorization: 'Bearer ' + getToken() } })
      const data = await res.blob()
      if (blobValidate(data)) {
        this.saveAs(new Blob([data]), decodeURIComponent(res.headers.get('download-filename') || ''))
      } else {
        this.printErrMsg(data)
      }
    } catch (err) {
      console.error(err)
      this.printErrMsg()
    }
  },
  async zip(url, name) {
    const fullUrl = getBaseApi() + url
    try {
      const res = await fetch(fullUrl, { headers: { Authorization: 'Bearer ' + getToken() } })
      const data = await res.blob()
      if (blobValidate(data)) {
        this.saveAs(new Blob([data], { type: 'application/zip' }), name)
      } else {
        this.printErrMsg(data)
      }
    } catch (err) {
      console.error(err)
      this.printErrMsg()
    }
  },
  saveAs(text, name, opts) {
    saveAs(text, name, opts)
  },
  async printErrMsg(data) {
    // data 是后端返回的 blob 错误体（JSON { code, msg, errCode }）；后端按语言渲染的 msg 优先，本地 errorCode 兜底
    let errMsg = errorCode['default']
    try {
      if (data && typeof data.text === 'function') {
        const rspObj = JSON.parse(await data.text())
        errMsg = rspObj.msg || errorCode[rspObj.code] || errorCode['default']
      }
    } catch (e) {
      console.error(e)
    }
    ElMessage.error(errMsg)
  },
}

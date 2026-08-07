import { ElMessage, ElMessageBox, ElNotification, ElLoading } from 'element-plus'

import { copyTextToClipboard, getClipboardFailureMessage } from '@/shared/libs/clipboard.js'

let loadingInstance

export const msg = (content) => ElMessage.info(content)
export const msgError = (content) => ElMessage.error(content)
export const msgSuccess = (content) => ElMessage.success(content)
export const msgWarning = (content) => ElMessage.warning(content)
export const alert = (content) => ElMessageBox.alert(content, '系统提示')
export const alertError = (content) => ElMessageBox.alert(content, '系统提示', { type: 'error' })
export const alertSuccess = (content) => ElMessageBox.alert(content, '系统提示', { type: 'success' })
export const alertWarning = (content) => ElMessageBox.alert(content, '系统提示', { type: 'warning' })
export const notify = (content) => ElNotification.info(content)
export const notifyError = (content) => ElNotification.error(content)
export const notifySuccess = (content) => ElNotification.success(content)
export const notifyWarning = (content) => ElNotification.warning(content)
export const confirm = (content) => ElMessageBox.confirm(content, '系统提示', { confirmButtonText: '确定', cancelButtonText: '取消', type: 'warning' })
export const prompt = (content) => ElMessageBox.prompt(content, '系统提示', { confirmButtonText: '确定', cancelButtonText: '取消', type: 'warning' })
export const loading = (content) => { loadingInstance = ElLoading.service({ lock: true, text: content, background: 'rgba(0, 0, 0, 0.7)' }) }
export const closeLoading = () => { loadingInstance.close() }

// 复制的唯一入口（含提示与失败归因）。底层实现在 shared/libs/clipboard.js，自 llysc 同步。
// [人工决策-2026-08-05 10:52:31] 此前本项目无统一复制封装，各页面自己拼 navigator.clipboard
// （如 biz/proxy_pool/tools.js），属「同一能力多个实现」。业务代码一律调本函数，禁止直接碰剪贴板 API
//
// 返回 boolean 而非 void [人工决策-2026-08-05 12:18:44]：调用方有「仅成功才做后续动作」的需求
// （v-copyText 指令的 callback、复制后关弹窗等）。本函数自己弹提示、不向上抛，若不回传结果，
// 调用方就只能假定成功——那正是 v-copyText 曾在权限失败时照样弹「复制成功」的根因。
//
// 两个选项的分工（notify 是修双弹回归时补的，见下）：
//   silent  成功提示是否带上被复制的内容（长文本如代码模板设 true，短标识值设 false 更直观）
//   notify  是否由本函数弹成功提示。默认 true；调用方自己会弹提示时必须传 false，
//           否则一次复制弹两条（回归判例：v-copyText 走本入口后，指令的 callback 又弹了一次
//           「复制成功」，tool/gen 页面因此出现「已复制」+「复制成功」两条）。
//           失败提示不受 notify 影响、恒弹：失败原因（内嵌页无权限等）只有这里知道，
//           且调用方拿到 false 时通常只是跳过后续动作、不会另弹错误。
export const copyToClipboard = async (text, { silent, notify = true } = {}) => {
  try {
    await copyTextToClipboard(text)
    if (notify) ElMessage.success(silent ? '已复制' : '已复制: ' + text)
    return true
  } catch (error) {
    console.error(error)
    ElMessage.error(getClipboardFailureMessage('复制失败', error))
    return false
  }
}

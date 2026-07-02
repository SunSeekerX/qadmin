import { ElMessage, ElMessageBox, ElNotification, ElLoading } from 'element-plus'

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

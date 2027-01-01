// token 改存统一 storage(localStorage)。localStorage 按 origin(含端口)隔离，
// dev 多实例(qadmin/llysc 不同端口)互不串号；token 经 Authorization 头发送、无需 cookie 语义
import { storage, AuthKeys } from '@/shared/libs/storage/index.js'

export function getToken() {
  return storage.get(AuthKeys.token, undefined)
}

export function setToken(token) {
  return storage.set(AuthKeys.token, token)
}

export function removeToken() {
  return storage.remove(AuthKeys.token)
}

export function normalizeCaptchaHtml(img) {
  if (!img) return ''
  const raw = String(img)
  return raw.includes('<svg') ? raw : `<img src="data:image/png;base64,${raw}" alt="captcha" />`
}

import { getToken } from '@/admin/libs/auth.js'
import { getWsPath, customUrl } from '@/shared/libs/backend_config.js'
import { env } from '@/shared/libs/env.js'

// 原生 WebSocket 客户端（浏览器内置，无需依赖），连当前后端的 WS，收 { event, data } 分发给订阅者
// 后端需启用 WebSocket（装 ws + WEBSOCKET_ENABLE=true + 取消 WebsocketModule 注释）
// 失败重连有上限，达上限后放弃（后端未启用时不刷屏）；站内信仍有 60s 轮询兜底

let socket = null
let manualClose = false
let retry = 0
const MAX_RETRY = 5
const listeners = new Map()

const buildUrl = () => {
  const token = encodeURIComponent(getToken() || '')
  const explicit = env.wsUrl
  if (explicit) return `${explicit}?token=${token}`
  // 自定义后端地址：从 HTTP URL 推导 WS URL
  if (customUrl.value) {
    try {
      const parsed = new URL(customUrl.value, location.href)
      const proto = parsed.protocol === 'https:' ? 'wss:' : 'ws:'
      return `${proto}//${parsed.host}/ws?token=${token}`
    } catch { return null }
  }
  const wsPath = getWsPath()
  if (!wsPath) return null
  const proto = location.protocol === 'https:' ? 'wss:' : 'ws:'
  return `${proto}//${location.host}${wsPath}?token=${token}`
}

// 订阅事件，返回取消订阅函数
export const onWsEvent = (event, handler) => {
  if (!listeners.has(event)) listeners.set(event, new Set())
  listeners.get(event).add(handler)
  return () => listeners.get(event)?.delete(handler)
}

const emit = (event, data) => {
  listeners.get(event)?.forEach((handler) => {
    try {
      handler(data)
    } catch (e) {
      console.error(e)
    }
  })
}

export const connectWebsocket = () => {
  if (!getToken()) return
  if (socket && (socket.readyState === WebSocket.OPEN || socket.readyState === WebSocket.CONNECTING)) return
  const wsUrl = buildUrl()
  if (!wsUrl) return
  manualClose = false
  try {
    socket = new WebSocket(wsUrl)
  } catch (e) {
    console.error(e)
    return
  }
  socket.onopen = () => {
    retry = 0
  }
  socket.onmessage = (ev) => {
    try {
      const msg = JSON.parse(ev.data)
      if (msg && msg.event) emit(msg.event, msg.data)
    } catch (e) {
      console.error(e)
    }
  }
  socket.onclose = () => {
    if (manualClose || retry >= MAX_RETRY) return
    retry++
    setTimeout(connectWebsocket, Math.min(retry * 2000, 10000))
  }
  socket.onerror = () => {
    if (socket) socket.close()
  }
}

export const disconnectWebsocket = () => {
  manualClose = true
  retry = 0
  if (socket) {
    socket.close()
    socket = null
  }
}

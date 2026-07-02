import { h, reactive, watch, onScopeDispose, toValue } from 'vue'
import { useRoute } from 'vue-router'
import { ElNotification, ElButton, ElMessage } from 'element-plus'

import { env } from '@/shared/libs/env.js'

// 构建时由 vite define 注入，标识当前运行的代码是哪一版
const currentHash = env.buildHash

// package.json 版本号，发版时手动更新
export const appVersion = env.appVersion

// 界面展示用：生产带构建 hash(v1.0.0 (59c8cae))，开发只显示版本号(v1.0.0)
export const versionLabel = env.isProd && currentHash ? `v${appVersion} (${currentHash})` : `v${appVersion}`

// 客户端主题 CSS 变量注入：client 主题层(useTheme)启动时注册当前 cssVars getter；
// 本后台版本提示用 ElNotification 不消费它，仅为兼容 theme 层 import（保持与同源 client 一致）
let clientThemeVarsGetter = null
export const setClientThemeVars = (getter) => { clientThemeVarsGetter = getter }
export const getClientThemeVars = () => (clientThemeVarsGetter ? clientThemeVarsGetter() : null)

// 内联版本号登记：按路由 path 计数。自带版本号的组件挂载时登记自己所在 path，
// 全局兜底徽章只看「当前 path」有没有登记，避免路由切换时新旧页登记数相互串扰
const inlineByPath = reactive({})
export const hasInlineVersionFor = (path) => (inlineByPath[path] || 0) > 0

const inc = (path) => { inlineByPath[path] = (inlineByPath[path] || 0) + 1 }
const dec = (path) => {
  const next = (inlineByPath[path] || 0) - 1
  if (next > 0) inlineByPath[path] = next
  else delete inlineByPath[path]
}

// 自带版本号的组件调用：登记自身所在路由 path，仅在版本号「真的可见」时计入。
// visible 可传 ref/getter/常量(默认 true)，收起/移出屏幕等不可见态会撤销登记，让全局徽章兜底。
export const useInlineVersion = (visible = true) => {
  const route = useRoute()
  let registered = null

  const sync = () => {
    const wantPath = toValue(visible) ? route.path : null
    if (registered === wantPath) return
    if (registered !== null) dec(registered)
    registered = wantPath
    if (registered !== null) inc(registered)
  }

  watch([() => route.path, () => toValue(visible)], sync, { immediate: true })
  onScopeDispose(() => { if (registered !== null) dec(registered) })
}

// 轮询间隔 5 分钟
const CHECK_INTERVAL = 5 * 60 * 1000

let timer = null
let notified = false

// 拉远端 build-info.txt 解析出最新版本信息，外部数据做容错；空值/N/A 视为无效
const normalizeHash = (hash) => (hash && hash !== 'N/A' ? hash : null)

// 解析 "Key: value" 行，取不到返回 null
const parseField = (text, key) => {
  const line = text.split('\n').find((l) => l.startsWith(key + ':'))
  return line ? line.slice(key.length + 1).trim() : null
}

// 返回 { version, hash, buildTime }，hash 走 normalize（空值/N/A → null）
const fetchRemoteInfo = async () => {
  const res = await fetch('/build-info.txt?t=' + Date.now(), { cache: 'no-store' }).catch(() => null)
  if (!res || !res.ok) return null
  const text = await res.text().catch(() => '')
  return {
    version: parseField(text, 'Version'),
    hash: normalizeHash(parseField(text, 'Build Hash')),
    buildTime: parseField(text, 'Build Time'),
  }
}

// 远端版本展示串：有版本号显示 v1.0.0 (hash)，缺版本号(老 build-info)退化为纯 hash
const formatRemoteVersion = (remote) => (remote.version ? `v${remote.version} (${remote.hash})` : remote.hash)

// 用 Element 通知提示发现新版本（管理后台只有后台一种形态，无客户端玻璃主题分支）
const notifyNewVersion = (remote) => {
  notified = true
  ElNotification({
    title: '发现新版本',
    duration: 0,
    type: 'warning',
    position: 'bottom-right',
    message: h('div', { class: 'flex flex-col gap-2' }, [
      h('div', { class: 'flex flex-col gap-0.5 text-sm' }, [
        h('div', `当前版本：${versionLabel}`),
        h('div', `新版本：${formatRemoteVersion(remote)}`),
        h('div', `发布时间：${remote.buildTime ?? '未知'}`),
      ]),
      h(ElButton, { type: 'primary', size: 'small', onClick: () => location.reload() }, () => '立即刷新'),
    ]),
  })
}

const check = async () => {
  if (notified) return
  const localHash = normalizeHash(currentHash)
  // 本地无有效 hash 无从对比，跳过避免误报
  if (!localHash) return
  const remote = await fetchRemoteInfo()
  if (remote?.hash && remote.hash !== localHash) {
    notifyNewVersion(remote)
    stopVersionCheck()
  }
}

// 手动检查更新：拉远端对比给反馈；不受 notified 限制、不影响轮询
export const checkForUpdates = async ({ latestText, errorText } = {}) => {
  const localHash = normalizeHash(currentHash)
  const remote = await fetchRemoteInfo()
  if (!remote?.hash || !localHash) return ElMessage.warning(errorText || '无法获取版本信息')
  if (remote.hash !== localHash) notifyNewVersion(remote)
  else ElMessage.success(latestText || '已是最新版本')
}

const onVisible = () => {
  if (document.visibilityState === 'visible') check()
}

// 在 App 挂载时启动：首屏立即检查一次 + 定时轮询 + 标签页重新可见时即时检查
export const startVersionCheck = () => {
  // 开发环境只显示版本号，不跑检测
  if (!env.isProd) return
  check()
  timer = setInterval(check, CHECK_INTERVAL)
  document.addEventListener('visibilitychange', onVisible)
}

export const stopVersionCheck = () => {
  if (timer) clearInterval(timer)
  timer = null
  document.removeEventListener('visibilitychange', onVisible)
}

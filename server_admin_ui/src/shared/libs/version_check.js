import { h, render, reactive, watch, onScopeDispose, toValue } from 'vue'
import { useRoute } from 'vue-router'

import { env } from '@/shared/libs/env.js'

// Element Plus 一律动态 import，且只允许在 admin 形态的分支里调用：
// 本模块的 versionLabel / useInlineVersion 被 client 入口消费(App.vue 徽章、floating_control_dock)，
// 而 client 域一律禁用 Element Plus(见 src/client/CLAUDE.md)。两层约束缺一不可——
// ① 顶层静态 import 会让 client → version_check → element-plus 成为静态依赖链，是否入包只能仰赖 tree-shaking；
// ② 光改动态 import 还不够：client 页在「检测到新版本」这个运行时分支上照样会把 EP 拉起来并弹 ElNotification。
// 故 client 形态走下面的自造玻璃提示(notifyClient)，EP 分支只服务 admin。
// admin 侧已 app.use(ElementPlus)，动态 import 命中已加载 chunk，无额外开销
const loadEp = () => import('element-plus')

// 当前文档是不是 client 形态：qadmin 是双入口分离构建(admin.html / index.html)，
// admin 入口在 index.html 静态带 data-admin-theme(见 theme_boot.js 注释)，client 由 theme 层设 data-client-theme，
// 两者永不共存于同一文档，故判「非 admin」即 client，比 llysc 单入口 SPA 那套动态增删属性的判定更可靠。
// 用 documentElement 属性而非 env/路由：本模块被两个入口共用，不能依赖任何一侧独有的运行时对象
const isClientShell = () => !document.documentElement.hasAttribute('data-admin-theme')

// 构建时由 vite define 注入，标识当前运行的代码是哪一版
const currentHash = env.buildHash

// package.json 版本号，发版时手动更新
export const appVersion = env.appVersion

// 本页构建时间（vite define 注入，与 build-info.txt 同源）
export const buildTime = env.buildTime || ''

// 本页构建 hash；空值/N/A 视为无效，侧栏不展示
export const buildHash = env.buildHash && env.buildHash !== 'N/A' ? env.buildHash : ''

// 界面展示用：生产带构建 hash(v1.0.0 (59c8cae))，开发只显示版本号(v1.0.0)
export const versionLabel = env.isProd && buildHash ? `v${appVersion} (${buildHash})` : `v${appVersion}`

// 客户端主题 CSS 变量注入：client 主题层(useTheme)在模块顶层注册当前 cssVars getter，
// 供下面 notifyClient / notifyClientMessage 给玻璃提示套主题（shared 层据此套主题而不反向依赖 client 目录）。
// 它同时充当「client 主题已就绪」的判据：为空说明玻璃类的 CSS 变量还没到位，分流会退回 Element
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
let checking = false

// 拉远端 build-info.txt 解析出最新版本信息，外部数据做容错；空值/N/A 视为无效
const normalizeHash = (hash) => (hash && hash !== 'N/A' ? hash : null)

// 解析 "Key: value" 行，取不到返回 null
const parseField = (text, key) => {
  const line = text.split('\n').find((l) => l.startsWith(key + ':'))
  return line ? line.slice(key.length + 1).trim() : null
}

// 返回 { version, hash, buildTime }，hash 走 normalize（空值/N/A → null）
// 显式超时：避免请求悬挂导致 checking 永不释放、自动/手动检查永久卡住
const FETCH_TIMEOUT_MS = 8000
const fetchRemoteInfo = async () => {
  const controller = new AbortController()
  const abortTimer = setTimeout(() => controller.abort(), FETCH_TIMEOUT_MS)
  try {
    const res = await fetch('/build-info.txt?t=' + Date.now(), { cache: 'no-store', signal: controller.signal }).catch((e) => {
      console.error(e)
      return null
    })
    if (!res || !res.ok) return null
    const text = await res.text().catch((e) => {
      console.error(e)
      return ''
    })
    return {
      version: parseField(text, 'Version'),
      hash: normalizeHash(parseField(text, 'Build Hash')),
      buildTime: parseField(text, 'Build Time'),
    }
  } finally {
    clearTimeout(abortTimer)
  }
}

// 远端版本展示串：有版本号显示 v1.0.0 (hash)，缺版本号(老 build-info)退化为纯 hash
const formatRemoteVersion = (remote) => (remote.version ? `v${remote.version} (${remote.hash})` : remote.hash)

// admin 形态：Element 通知 + 立即刷新按钮，常驻不自动消失
const notifyAdmin = async (remote) => {
  const { ElNotification, ElButton } = await loadEp()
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

// client 形态：自造玻璃提示，零 Element Plus。套 client 主题——cssVars 注入提示根节点，
// 内部用全局主题类 .glass-card(玻璃外壳)/.t-text(文字)/.t-text-secondary(次要)/.t-btn-primary(主操作)/.t-btn(关闭)。
// 手动 createElement + render 而非挂进组件树：本模块是无组件上下文的纯 js 层，且提示要盖在所有页面之上
const notifyClient = (remote) => {
  const container = document.createElement('div')
  document.body.appendChild(container)
  const dismiss = () => { render(null, container); container.remove() }
  const infoRow = (label, value) => h('div', { class: 'flex items-center justify-between gap-6 text-sm' }, [
    h('span', { class: 't-text-secondary' }, label),
    h('span', { class: 'font-medium tabular-nums' }, value),
  ])
  const vnode = h('div', {
    class: 'glass-card t-text fixed bottom-6 left-1/2 -translate-x-1/2 z-2000 flex flex-col gap-3 !p-4 w-80 max-w-[calc(100vw-2rem)]',
    style: clientThemeVarsGetter?.() ?? {},
  }, [
    h('div', { class: 'flex items-center gap-2' }, [
      h('span', { class: 'text-sm font-semibold flex-1' }, '发现新版本'),
      h('button', { class: 't-btn flex items-center justify-center w-7 h-7 rounded-lg text-lg leading-none flex-shrink-0 border-none cursor-pointer', onClick: dismiss }, '×'),
    ]),
    h('div', { class: 'flex flex-col gap-1.5' }, [
      infoRow('当前版本', versionLabel),
      infoRow('新版本', formatRemoteVersion(remote)),
      infoRow('发布时间', remote.buildTime ?? '未知'),
    ]),
    h('button', { class: 't-btn-primary border-none w-full text-sm font-medium py-2 rounded-xl cursor-pointer', onClick: () => location.reload() }, '立即刷新'),
  ])
  render(vnode, container)
}

// client 轻提示（自动消失），同样零 EP；文案由调用方传入
const notifyClientMessage = (message) => {
  const container = document.createElement('div')
  document.body.appendChild(container)
  const vnode = h('div', {
    class: 'glass-card t-text fixed bottom-6 left-1/2 -translate-x-1/2 z-2000 flex items-center gap-2 !px-5 !py-3 text-sm font-medium',
    style: clientThemeVarsGetter?.() ?? {},
  }, message)
  render(vnode, container)
  setTimeout(() => { render(null, container); container.remove() }, 2500)
}

// 形态分流：client 走自造玻璃件(不碰 EP，见 loadEp 上方注释)，admin 走 Element。
// clientThemeVarsGetter 为空说明 client 主题层还没启动(理论上 client 页必经 useTheme)，
// 此时玻璃类的 CSS 变量缺失会渲染成裸提示，宁可退回 Element 也不给用户一个没样式的框
const notifyNewVersion = async (remote) => {
  if (isClientShell() && clientThemeVarsGetter) return notifyClient(remote)
  await notifyAdmin(remote)
}

const check = async () => {
  if (notified || checking) return
  checking = true
  try {
    const localHash = normalizeHash(currentHash)
    // 本地无有效 hash 无从对比，跳过避免误报
    if (!localHash) return
    const remote = await fetchRemoteInfo()
    if (remote?.hash && remote.hash !== localHash) {
      // 提示成功后才置位并停轮询; EP chunk 加载失败可下次重试
      try {
        await notifyNewVersion(remote)
        notified = true
        stopVersionCheck()
      } catch (e) {
        console.error(e)
      }
    }
  } finally {
    checking = false
  }
}

// 手动检查更新：拉远端对比给反馈；不受 notified 限制（可再次弹出）。
// 与自动 check 共用 checking，避免并发双弹；发现新版本仍停轮询。
// 轻提示同样按形态分流，client 侧不碰 EP（当前只有 admin 侧 Sidebar 在调，分流是为将来 client 加入口时不出错）
const toast = async (kind, text) => {
  if (isClientShell() && clientThemeVarsGetter) return notifyClientMessage(text)
  const { ElMessage } = await loadEp()
  ElMessage[kind](text)
}

export const checkForUpdates = async ({ latestText, errorText } = {}) => {
  // 等自动检测让出锁，避免与 check() 并发双弹
  while (checking) await new Promise((resolve) => setTimeout(resolve, 50))
  checking = true
  try {
    const localHash = normalizeHash(currentHash)
    const remote = await fetchRemoteInfo()
    if (!remote?.hash || !localHash) return await toast('warning', errorText || '无法获取版本信息')
    if (remote.hash !== localHash) {
      await notifyNewVersion(remote)
      notified = true
      stopVersionCheck()
      return
    }
    await toast('success', latestText || '已是最新版本')
  } finally {
    checking = false
  }
}

// check 是 async 且经事件/定时器触发，一律带 catch 防 unhandled rejection
const runCheck = () => check().catch((e) => console.error(e))

const onVisible = () => {
  if (document.visibilityState === 'visible') runCheck()
}

// 在 App 挂载时启动：首屏立即检查一次 + 定时轮询 + 标签页重新可见时即时检查
export const startVersionCheck = () => {
  // 开发环境只显示版本号，不跑检测
  if (!env.isProd) return
  runCheck()
  timer = setInterval(runCheck, CHECK_INTERVAL)
  document.addEventListener('visibilitychange', onVisible)
}

export const stopVersionCheck = () => {
  if (timer) clearInterval(timer)
  timer = null
  document.removeEventListener('visibilitychange', onVisible)
}

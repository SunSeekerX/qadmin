import { nextTick } from 'vue'

import '@/shared/styles/realtime_flash.css'

const FLASH_DURATION = 500
const FLASH_INTERVAL = 1000
const ignoredSelector = 'input,textarea,select,button,pre,code,[contenteditable="true"],[data-realtime-flash="off"],.el-input,.el-input-number,.el-select,.el-cascader,.el-date-editor,.el-checkbox,.el-radio,.el-switch,.el-slider'
const pending = new Map()
const lastFlash = new WeakMap()
const animations = new Set()
let observer, motionPreference, preferenceObserver, batches = 0, frame = 0

// 数值连同单位比较, 跳过时刻和日期; 尾零、千分位及数值与单位间的空格不触发提示.
const numbersOf = (text) => {
  if (/\b\d{4}[-/]\d{1,2}[-/]\d{1,2}\b|\b\d{1,2}:\d{2}(?::\d{2})?\b/.test(text)) return null
  const values = Array.from(text.matchAll(/([+-]?\d+(?:[.,]\d+)*)(?:\s*([a-zA-Z%]+(?:\/[a-zA-Z]+)?|万亿|亿|万|毫秒|分钟|小时|秒|分|时|天))?/g),
    ([, value, unit = '']) => `${Number(value.replaceAll(',', ''))} ${unit}`)
  return values.length ? values : null
}
const sameNumbers = (before, after) =>
  before.length === after.length && before.every((value, index) => Object.is(value, after[index]))
const canAnimate = () => !document.hidden && !motionPreference.matches &&
  document.documentElement.dataset.displayMotion !== 'reduced' &&
  !document.documentElement.hasAttribute('data-theme-changing')

const cancelVisuals = () => {
  if (canAnimate()) return
  cancelAnimationFrame(frame)
  frame = 0
  pending.clear()
  for (const animation of animations) animation.cancel()
  animations.clear()
}

const collect = (records) => {
  if (!canAnimate()) return
  for (const record of records) {
    let element, previous, current
    if (record.type === 'characterData') {
      element = record.target.parentElement
      previous = record.oldValue
      current = record.target.data
    } else {
      // 新增、移除和移动整行均不闪, 只处理已有元素内的文本替换.
      const nodes = [...record.removedNodes, ...record.addedNodes]
      if (!record.removedNodes.length || nodes.some(node => node.nodeType === Node.ELEMENT_NODE)) continue
      element = record.target
      previous = [...record.removedNodes].map(node => node.textContent).join('')
      current = [...record.addedNodes].map(node => node.textContent).join('')
    }
    if (!(element instanceof HTMLElement) || element.closest(ignoredSelector)) continue
    const before = numbersOf(previous), after = numbersOf(current)
    if (!before || !after || sameNumbers(before, after) || pending.has(element)) continue
    pending.set(element, before)
  }
}

const paint = () => {
  frame = 0
  if (!canAnimate()) { pending.clear(); return }
  const now = performance.now(), visible = []
  const color = getComputedStyle(document.documentElement).getPropertyValue('--realtime-flash-color').trim()
  // 先统一读取可见性和原阴影, 再启动动画, 避免逐项读写造成布局抖动.
  for (const [element, previous] of pending) {
    if (!element.isConnected || now - (lastFlash.get(element) ?? -Infinity) < FLASH_INTERVAL) continue
    const current = numbersOf(element.textContent)
    if (!current || sameNumbers(previous, current)) continue
    const rect = element.getBoundingClientRect()
    if (!rect.width || !rect.height || rect.bottom <= 0 || rect.top >= innerHeight || rect.right <= 0 || rect.left >= innerWidth) continue
    const style = getComputedStyle(element)
    if (style.visibility !== 'visible' || style.opacity === '0') continue
    visible.push({ element, shadow: style.boxShadow === 'none' ? '' : `, ${style.boxShadow}` })
  }
  pending.clear()
  for (const { element, shadow } of visible) {
    lastFlash.set(element, now)
    // inset 覆盖在原背景之上, 保留状态底色、文字色和原有阴影, 不添加 DOM 或改布局.
    const animation = element.animate([
      { boxShadow: `inset 0 0 0 9999px ${color}${shadow}` },
      { boxShadow: `inset 0 0 0 9999px transparent${shadow}` },
    ], { duration: FLASH_DURATION, easing: 'ease-out' })
    animation.id = 'realtime-value-flash'
    animations.add(animation)
    animation.onfinish = animation.oncancel = () => animations.delete(animation)
  }
}

const initialize = () => {
  if (observer) return
  motionPreference = matchMedia('(prefers-reduced-motion: reduce)')
  motionPreference.addEventListener('change', cancelVisuals)
  document.addEventListener('visibilitychange', cancelVisuals)
  preferenceObserver = new MutationObserver(cancelVisuals)
  preferenceObserver.observe(document.documentElement, { attributes: true, attributeFilter: ['data-display-motion', 'data-theme-changing'] })
  observer = new MutationObserver(collect)
}

// 仅包住同步的数据提交, 不包网络等待. 一批 Vue 更新结束即断开观察, 不常驻扫描页面.
export const withRealtimeFlash = (update, { initial = false } = {}) => {
  if (initial || typeof document === 'undefined' || !document.body) return update()
  initialize()
  if (!canAnimate()) return update()
  if (batches++ === 0) observer.observe(document.body, { subtree: true, childList: true, characterData: true, characterDataOldValue: true })
  try {
    return update()
  } finally {
    const finish = () => {
      collect(observer.takeRecords())
      if (--batches === 0) observer.disconnect()
      if (pending.size && !frame) frame = requestAnimationFrame(paint)
    }
    nextTick().then(finish, error => { finish(); console.error('[realtime_flash] Vue update failed', error) })
      .catch(error => console.error('[realtime_flash] scheduling failed', error))
  }
}

// 每个独立快照订阅建立自己的基线, 首次加载不闪; 重新订阅时创建新实例.
export const createRealtimeUpdater = () => {
  let initialized = false, initializing = false
  return update => {
    const result = withRealtimeFlash(update, { initial: !initialized })
    if (!initialized && !initializing) {
      initializing = true
      nextTick().then(() => { initialized = true }).catch(error => {
        initializing = false
        console.error('[realtime_flash] baseline failed', error)
      })
    }
    return result
  }
}

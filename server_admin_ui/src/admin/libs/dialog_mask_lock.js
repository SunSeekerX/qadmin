// 点遮罩不关 v2: 遮罩文案 + 晃动 + 真实双击关闭(≤350ms 且 ≤24px) + Esc 拦截抖动
// el-dialog / ElMessageBox 点遮罩不关时,给 overlay 加 dialog-mask-lock,注入文案并在点击时晃对话框
// 强锁(dialog-mask-lock-strict 或非双击态): 单击/双击均不关; 普通锁(dialog-mask-lock-dblclick): ≤350ms 且 ≤24px 快速双击走完整关闭链(含 before-close)
// 禁 Esc(dialog-mask-lock-no-esc): 顶层 overlay 按 Escape 时触发 400ms 抖动 + 底部提示高亮

export const DIALOG_MASK_LOCK_HINT = '点空白处不会关闭，请点对话框内按钮'
export const DIALOG_MASK_DBLCLICK_HINT = '单击空白不会关闭，快速双击空白或点弹窗内按钮关闭'

export const SHAKE_MS = 400
export const DOUBLE_CLICK_MS = 350
export const DOUBLE_CLICK_MAX_DISTANCE = 24

export const LOCK_CLASS = 'dialog-mask-lock'
export const STRICT_CLASS = 'dialog-mask-lock-strict'
export const DBLCLICK_CLASS = 'dialog-mask-lock-dblclick'
export const NO_ESC_CLASS = 'dialog-mask-lock-no-esc'
const HINT_CLASS = 'dialog-mask-lock-hint'
const PANEL_SELECTOR = '.el-dialog, .el-message-box, .dialog-mask-lock-panel, [data-mask-lock-panel]'
const POPPER_SELECTOR = '.el-popper, .el-select-dropdown'

const overlayCloseHandlers = new WeakMap()
const overlayStates = new WeakMap()
let escapeListenerTarget = null
let installedObserver = null

const isElement = (node) => Boolean(node && typeof node === 'object' && node.nodeType === 1)

export const registerDialogMaskCloseHandler = (overlay, handler) => {
  if (isElement(overlay) && typeof handler === 'function') {
    overlayCloseHandlers.set(overlay, handler)
  }
}

export const unregisterDialogMaskCloseHandler = (overlay) => {
  if (isElement(overlay)) {
    overlayCloseHandlers.delete(overlay)
  }
}

const hasDangerSemantic = (opts) => {
  if (!opts) return false
  if (opts.type === 'warning' || opts.type === 'error') return true
  if (typeof opts.confirmButtonClass === 'string' && /(?:danger|warning)/i.test(opts.confirmButtonClass)) return true
  if (typeof opts.customClass === 'string' && /danger/i.test(opts.customClass)) return true
  return false
}

const isExplicitStrictOptions = (opts) =>
  Boolean(opts && (opts.maskLockStrict === true || opts.strictMaskLock === true || opts.doubleClickClose === false))

export const resolveMessageBoxLockMode = (kind, opts) => {
  if (opts?.closeOnClickModal === true) {
    return { locked: false, strict: false, noEsc: false }
  }
  const danger = hasDangerSemantic(opts)
  const explicitStrict = isExplicitStrictOptions(opts)
  const explicitLock = opts?.closeOnClickModal === false
  const noEscOption = Boolean(opts?.closeOnPressEscape === false || opts?.showClose === false)

  if (kind === 'alert') {
    return {
      locked: true,
      strict: true,
      noEsc: opts?.closeOnPressEscape !== true || opts?.showClose === false,
    }
  }
  if (kind === 'prompt') {
    return {
      locked: true,
      strict: danger || explicitStrict || noEscOption,
      noEsc: noEscOption,
    }
  }
  if (danger || explicitStrict) {
    return {
      locked: true,
      strict: true,
      noEsc: noEscOption,
    }
  }
  if (explicitLock) {
    return {
      locked: true,
      strict: noEscOption,
      noEsc: noEscOption,
    }
  }
  return { locked: false, strict: false, noEsc: false }
}

const appendModalClasses = (prev, classes) => {
  const existing = typeof prev === 'string' ? prev.split(/\s+/).filter(Boolean) : []
  const merged = [...existing]
  for (const cls of classes) {
    if (!merged.includes(cls)) merged.push(cls)
  }
  return merged.join(' ')
}

export const withLockClass = (opts, kind = 'confirm') => {
  const next = { ...(opts || {}) }
  const mode = resolveMessageBoxLockMode(kind, next)
  if (!mode.locked) return next
  next.closeOnClickModal = false
  if (mode.noEsc && next.closeOnPressEscape === undefined) {
    next.closeOnPressEscape = false
  }
  const classes = [LOCK_CLASS, mode.strict ? STRICT_CLASS : DBLCLICK_CLASS]
  if (mode.noEsc) classes.push(NO_ESC_CLASS)
  next.modalClass = appendModalClasses(next.modalClass, classes)
  return next
}

// EP 重载: fn(msg, title, opts, appContext) 或 fn(msg, opts)
const wrapBoxFn = (fn, kind) => {
  if (fn.__dialogMaskLockWrapped) return fn
  const wrapped = (message, title, options, ...rest) => {
    if (title && typeof title === 'object' && options === undefined) {
      return fn(message, withLockClass(title, kind), ...rest)
    }
    return fn(message, title, withLockClass(options, kind), ...rest)
  }
  wrapped.__dialogMaskLockWrapped = true
  return wrapped
}

const isOverlayRoot = (el) => {
  if (!isElement(el)) return false
  if (el.classList?.contains('el-dialog') || el.classList?.contains('el-message-box')) return false
  if (el.parentElement?.closest?.('.el-overlay')) return false
  return true
}

const isLockedOverlay = (overlay) => Boolean(overlay.classList?.contains(LOCK_CLASS))

const isStrictOverlay = (overlay) => {
  if (overlay.classList.contains(STRICT_CLASS) || overlay.dataset?.maskLockStrict === '1') return true
  return !overlay.classList.contains(DBLCLICK_CLASS)
}

const isNoEscOverlay = (overlay) => {
  if (overlay.classList.contains(NO_ESC_CLASS) || overlay.dataset?.maskLockNoEsc === '1') return true
  if (isStrictOverlay(overlay)) {
    const closeBtn = overlay.querySelector?.('.el-dialog__headerbtn, .el-message-box__headerbtn')
    if (!closeBtn || closeBtn.disabled) return true
  }
  return false
}

const isInsidePanel = (target) => {
  const el = isElement(target) ? target : target?.parentElement
  return Boolean(isElement(el) && el.closest?.(PANEL_SELECTOR))
}

const getEventPoint = (ev) => {
  if (!ev) return null
  const x = ev.clientX
  const y = ev.clientY
  if (typeof x !== 'number' || typeof y !== 'number' || !Number.isFinite(x) || !Number.isFinite(y)) {
    return null
  }
  // 键盘触发/无坐标合成 click() 常为 (0,0) 且 detail=0，按无坐标事件处理
  if (x === 0 && y === 0 && ev.detail === 0) return null
  return { x, y }
}

const isWithinDoubleClickDistance = (state, point) => {
  if (!point || state.armX == null || state.armY == null) return true
  return Math.hypot(point.x - state.armX, point.y - state.armY) <= DOUBLE_CLICK_MAX_DISTANCE
}

const clearArm = (state) => {
  state.armed = false
  state.armX = null
  state.armY = null
  if (state.armTimer) {
    clearTimeout(state.armTimer)
    state.armTimer = null
  }
}

const armClick = (state, point) => {
  clearArm(state)
  state.armed = true
  state.armX = point ? point.x : null
  state.armY = point ? point.y : null
  state.armTimer = setTimeout(() => {
    state.armed = false
    state.armX = null
    state.armY = null
    state.armTimer = null
  }, DOUBLE_CLICK_MS)
}

const clearShake = (overlay, state) => {
  if (state.shakeTimer) {
    clearTimeout(state.shakeTimer)
    state.shakeTimer = null
  }
  overlay.classList.remove('dialog-shaking')
  state.hint.classList.remove('is-active')
}

const triggerShake = (overlay, state, restart = false) => {
  if (overlay.classList.contains('dialog-shaking')) {
    if (!restart) return
    clearShake(overlay, state)
    // 强制重排以重新播放关键帧(窗口刚过 350ms 或超距重新单击时立即给出新一轮抖动反馈)
    void overlay.offsetWidth
  }
  overlay.classList.add('dialog-shaking')
  state.hint.classList.add('is-active')
  state.shakeTimer = setTimeout(() => {
    overlay.classList.remove('dialog-shaking')
    state.hint.classList.remove('is-active')
    state.shakeTimer = null
  }, SHAKE_MS)
}

const requestOverlayClose = (overlay) => {
  const registered = overlayCloseHandlers.get(overlay)
  if (typeof registered === 'function') {
    registered()
    return
  }
  const closeBtn = overlay.querySelector?.('.el-dialog__headerbtn, .el-message-box__headerbtn')
  if (closeBtn && !closeBtn.disabled && typeof closeBtn.click === 'function') {
    closeBtn.click()
  }
}

export const syncOverlayState = (overlay) => {
  const state = overlayStates.get(overlay)
  if (!state) return
  if (!isLockedOverlay(overlay)) {
    clearArm(state)
    clearShake(overlay, state)
    return
  }
  const strict = isStrictOverlay(overlay)
  const expectedText = strict ? DIALOG_MASK_LOCK_HINT : DIALOG_MASK_DBLCLICK_HINT
  if (state.hint.textContent !== expectedText) {
    state.hint.textContent = expectedText
  }
  if (strict) {
    clearArm(state)
  }
}

export const bindOverlay = (overlay) => {
  if (!isOverlayRoot(overlay)) return
  if (overlayStates.has(overlay)) {
    syncOverlayState(overlay)
    return
  }
  if (!isLockedOverlay(overlay)) return

  let hint = overlay.querySelector?.(`:scope > .${HINT_CLASS}`) || null
  if (!hint) {
    hint = document.createElement('p')
    hint.className = HINT_CLASS
    overlay.appendChild(hint)
  }

  const state = {
    hint,
    shakeTimer: null,
    armTimer: null,
    armed: false,
    armX: null,
    armY: null,
    downInsidePanel: false,
  }
  overlayStates.set(overlay, state)
  syncOverlayState(overlay)

  const onDown = (e) => {
    const inside = isInsidePanel(e.target)
    state.downInsidePanel = inside
    if (inside) {
      clearArm(state)
    }
  }
  overlay.addEventListener('pointerdown', onDown, true)
  overlay.addEventListener('mousedown', onDown, true)

  overlay.addEventListener('click', (e) => {
    const downInside = state.downInsidePanel
    state.downInsidePanel = false
    if (downInside || isInsidePanel(e.target) || !isLockedOverlay(overlay)) return

    if (isStrictOverlay(overlay)) {
      clearArm(state)
      triggerShake(overlay, state, false)
      return
    }

    const point = getEventPoint(e)
    if (state.armed && isWithinDoubleClickDistance(state, point)) {
      clearArm(state)
      clearShake(overlay, state)
      requestOverlayClose(overlay)
      return
    }

    armClick(state, point)
    triggerShake(overlay, state, true)
  })
}

const isElementVisible = (el) => {
  if (!isElement(el) || el.isConnected === false || el.hidden) return false
  let cur = el
  while (isElement(cur)) {
    if (cur.hidden) return false
    if (cur.style?.display === 'none' || cur.style?.visibility === 'hidden') return false
    if (typeof getComputedStyle === 'function') {
      const cs = getComputedStyle(cur)
      if (cs && (cs.display === 'none' || cs.visibility === 'hidden')) return false
    }
    cur = cur.parentElement
  }
  return true
}

const getZIndex = (el) => {
  const raw = (typeof getComputedStyle === 'function' ? getComputedStyle(el)?.zIndex : null) || el.style?.zIndex
  const parsed = Number.parseInt(raw, 10)
  return Number.isFinite(parsed) ? parsed : 0
}

const hasOpenPopper = () => {
  if (typeof document === 'undefined') return false
  const poppers = document.querySelectorAll(POPPER_SELECTOR)
  for (const p of poppers) {
    if (!isElementVisible(p)) continue
    if (p.getAttribute?.('aria-hidden') === 'true') continue
    if (p.getAttribute?.('role') === 'tooltip') continue
    return true
  }
  return false
}

export const findTopVisibleOverlay = () => {
  if (typeof document === 'undefined') return null
  const candidates = document.querySelectorAll(`.el-overlay, .${LOCK_CLASS}`)
  let top = null
  let topZ = -Infinity
  for (const el of candidates) {
    if (!isOverlayRoot(el) || !isElementVisible(el)) continue
    const z = getZIndex(el)
    if (z >= topZ) {
      top = el
      topZ = z
    }
  }
  return top
}

export const triggerOverlayShake = (overlay, restart = false) => {
  if (!isOverlayRoot(overlay) || !isLockedOverlay(overlay)) return false
  bindOverlay(overlay)
  const state = overlayStates.get(overlay)
  if (!state) return false
  clearArm(state)
  triggerShake(overlay, state, restart)
  return true
}

export const handleEscapeKeydown = (e) => {
  if (!e || e.key !== 'Escape' || e.repeat || e.defaultPrevented) return false
  if (hasOpenPopper()) return false
  const top = findTopVisibleOverlay()
  if (!top || !isLockedOverlay(top) || !isNoEscOverlay(top)) return false
  return triggerOverlayShake(top, false)
}

const scan = (records) => {
  if (Array.isArray(records)) {
    for (const rec of records) {
      if (rec.type === 'attributes' && isElement(rec.target) && overlayStates.has(rec.target)) {
        syncOverlayState(rec.target)
      }
    }
  }
  if (typeof document === 'undefined') return
  document.querySelectorAll(`.${LOCK_CLASS}`).forEach(bindOverlay)
}

export const uninstallDialogMaskLock = () => {
  if (escapeListenerTarget) {
    escapeListenerTarget.removeEventListener('keydown', handleEscapeKeydown, true)
    escapeListenerTarget = null
  }
  if (installedObserver) {
    installedObserver.disconnect()
    installedObserver = null
  }
}

export const installDialogMaskLock = (ElMessageBox) => {
  if (ElMessageBox) {
    // alert 默认强锁; prompt(含输入框)默认锁遮罩(危险/禁Esc强锁,其余双击关闭); confirm 危险语义默认强锁,其余显式 false 双击关闭
    if (typeof ElMessageBox.alert === 'function') {
      ElMessageBox.alert = wrapBoxFn(ElMessageBox.alert.bind(ElMessageBox), 'alert')
    }
    if (typeof ElMessageBox.confirm === 'function') {
      ElMessageBox.confirm = wrapBoxFn(ElMessageBox.confirm.bind(ElMessageBox), 'confirm')
    }
    if (typeof ElMessageBox.prompt === 'function') {
      ElMessageBox.prompt = wrapBoxFn(ElMessageBox.prompt.bind(ElMessageBox), 'prompt')
    }
  }
  scan()
  if (typeof window !== 'undefined' && typeof window.addEventListener === 'function') {
    if (escapeListenerTarget && escapeListenerTarget !== window) {
      escapeListenerTarget.removeEventListener('keydown', handleEscapeKeydown, true)
      escapeListenerTarget = null
    }
    if (!escapeListenerTarget) {
      window.addEventListener('keydown', handleEscapeKeydown, true)
      escapeListenerTarget = window
    }
  }
  if (typeof MutationObserver === 'function' && typeof document !== 'undefined' && document.body) {
    if (installedObserver) installedObserver.disconnect()
    installedObserver = new MutationObserver(scan)
    installedObserver.observe(document.body, {
      childList: true,
      subtree: true,
      attributes: true,
      attributeFilter: ['class', 'data-mask-lock-strict', 'data-mask-lock-no-esc'],
    })
  }
}

import assert from 'node:assert/strict'
import test from 'node:test'

import {
  DBLCLICK_CLASS,
  DIALOG_MASK_DBLCLICK_HINT,
  DIALOG_MASK_LOCK_HINT,
  LOCK_CLASS,
  NO_ESC_CLASS,
  STRICT_CLASS,
  bindOverlay,
  handleEscapeKeydown,
  installDialogMaskLock,
  registerDialogMaskCloseHandler,
  resolveMessageBoxLockMode,
  syncOverlayState,
  uninstallDialogMaskLock,
  withLockClass,
} from './dialog_mask_lock.js'

const createClassList = (initial = []) => {
  const set = new Set(initial)
  return {
    add: (...names) => names.forEach((n) => n && set.add(n)),
    remove: (...names) => names.forEach((n) => set.delete(n)),
    contains: (name) => set.has(name),
    toArray: () => [...set],
  }
}

const matchesSimpleSelector = (el, selector) => {
  const parts = selector.split(',').map((s) => s.trim()).filter(Boolean)
  return parts.some((part) => {
    const clean = part.replace(/^:scope\s*>\s*/, '')
    if (clean.startsWith('.')) return el.classList.contains(clean.slice(1))
    const attrMatch = clean.match(/^\[([a-zA-Z0-9_-]+)(?:="([^"]*)")?\]$/)
    if (attrMatch) {
      const val = el.getAttribute(attrMatch[1])
      return attrMatch[2] === undefined ? val !== null : val === attrMatch[2]
    }
    return false
  })
}

const createMockElement = (tag = 'div', { classes = [], attrs = {}, style = {}, dataset = {} } = {}) => {
  const listeners = new Map()
  const children = []
  const attrMap = new Map(Object.entries(attrs))
  const el = {
    nodeType: 1,
    tagName: tag.toUpperCase(),
    classList: createClassList(classes),
    style: { ...style },
    dataset: { ...dataset },
    hidden: false,
    isConnected: true,
    parentElement: null,
    children,
    textContent: '',
    offsetWidth: 100,
    get className() {
      return el.classList.toArray().join(' ')
    },
    set className(val) {
      el.classList = createClassList(String(val || '').split(/\s+/).filter(Boolean))
    },
    getAttribute: (name) => (attrMap.has(name) ? attrMap.get(name) : null),
    setAttribute: (name, value) => {
      attrMap.set(name, String(value))
    },
    appendChild: (child) => {
      child.parentElement = el
      children.push(child)
      return child
    },
    addEventListener: (type, fn, capture = false) => {
      const key = `${type}:${Boolean(capture)}`
      if (!listeners.has(key)) listeners.set(key, [])
      listeners.get(key).push(fn)
    },
    removeEventListener: (type, fn, capture = false) => {
      const key = `${type}:${Boolean(capture)}`
      const list = listeners.get(key)
      if (!list) return
      const idx = list.indexOf(fn)
      if (idx !== -1) list.splice(idx, 1)
    },
    dispatch: (type, event = {}) => {
      const ev = { type, target: el, currentTarget: el, ...event }
      const cap = listeners.get(`${type}:true`) || []
      for (const fn of [...cap]) fn(ev)
      const bub = listeners.get(`${type}:false`) || []
      for (const fn of [...bub]) fn(ev)
      return ev
    },
    closest: (selector) => {
      let cur = el
      while (cur) {
        if (matchesSimpleSelector(cur, selector)) return cur
        cur = cur.parentElement
      }
      return null
    },
    querySelectorAll: (selector) => {
      const out = []
      const directOnly = selector.trim().startsWith(':scope >')
      const walk = (node) => {
        for (const child of node.children) {
          if (matchesSimpleSelector(child, selector)) out.push(child)
          if (!directOnly) walk(child)
        }
      }
      walk(el)
      return out
    },
    querySelector: (selector) => el.querySelectorAll(selector)[0] || null,
  }
  return el
}

const installMockDom = () => {
  const prevWindow = globalThis.window
  const prevDocument = globalThis.document
  const prevGetComputedStyle = globalThis.getComputedStyle

  const body = createMockElement('body')
  const winListeners = new Map()
  const mockWindow = {
    addEventListener: (type, fn, capture = false) => {
      const key = `${type}:${Boolean(capture)}`
      if (!winListeners.has(key)) winListeners.set(key, [])
      winListeners.get(key).push(fn)
    },
    removeEventListener: (type, fn, capture = false) => {
      const key = `${type}:${Boolean(capture)}`
      const list = winListeners.get(key)
      if (!list) return
      const idx = list.indexOf(fn)
      if (idx !== -1) list.splice(idx, 1)
    },
    dispatchKeydown: (event) => {
      const key = 'keydown:true'
      for (const fn of [...(winListeners.get(key) || [])]) fn(event)
    },
    listenerCount: (type, capture = true) => (winListeners.get(`${type}:${Boolean(capture)}`) || []).length,
  }
  const mockDocument = {
    body,
    createElement: (tag) => createMockElement(tag),
    querySelectorAll: (selector) => body.querySelectorAll(selector),
  }

  globalThis.window = mockWindow
  globalThis.document = mockDocument
  globalThis.getComputedStyle = (el) => ({
    display: el.style?.display || 'block',
    visibility: el.style?.visibility || 'visible',
    zIndex: el.style?.zIndex || 'auto',
  })

  const restore = () => {
    uninstallDialogMaskLock()
    globalThis.window = prevWindow
    globalThis.document = prevDocument
    globalThis.getComputedStyle = prevGetComputedStyle
  }
  return { body, mockWindow, mockDocument, restore }
}

const wait = (ms) => new Promise((resolve) => setTimeout(resolve, ms))

test('P2 #6: resolveMessageBoxLockMode 与 ElMessageBox 包装满足 prompt/confirm/alert 与显式豁免契约', () => {
  const { restore } = installMockDom()
  try {
    assert.deepEqual(resolveMessageBoxLockMode('alert', {}), {
      locked: true,
      strict: true,
      noEsc: true,
    })
    assert.deepEqual(resolveMessageBoxLockMode('alert', { closeOnPressEscape: true }), {
      locked: true,
      strict: true,
      noEsc: false,
    })

    const promptDefault = withLockClass({ confirmButtonText: '确认解封' }, 'prompt')
    assert.equal(promptDefault.closeOnClickModal, false)
    assert.ok(promptDefault.modalClass.includes(LOCK_CLASS))
    assert.ok(promptDefault.modalClass.includes(DBLCLICK_CLASS))
    assert.ok(!promptDefault.modalClass.includes(STRICT_CLASS))

    const promptDanger = withLockClass({ type: 'warning' }, 'prompt')
    assert.equal(promptDanger.closeOnClickModal, false)
    assert.ok(promptDanger.modalClass.includes(STRICT_CLASS))

    const promptNoEsc = withLockClass({ closeOnPressEscape: false }, 'prompt')
    assert.ok(promptNoEsc.modalClass.includes(STRICT_CLASS))
    assert.ok(promptNoEsc.modalClass.includes(NO_ESC_CLASS))

    for (const opts of [
      { type: 'warning' },
      { type: 'error' },
      { confirmButtonClass: 'el-button--danger' },
      { confirmButtonClass: 'btn-warning-confirm' },
      { customClass: 'confirm-danger-modal' },
      { maskLockStrict: true },
    ]) {
      const next = withLockClass(opts, 'confirm')
      assert.equal(next.closeOnClickModal, false)
      assert.ok(next.modalClass.includes(LOCK_CLASS))
      assert.ok(next.modalClass.includes(STRICT_CLASS))
    }

    const confirmExplicitLock = withLockClass({ type: 'info', closeOnClickModal: false }, 'confirm')
    assert.equal(confirmExplicitLock.closeOnClickModal, false)
    assert.ok(confirmExplicitLock.modalClass.includes(DBLCLICK_CLASS))
    assert.ok(!confirmExplicitLock.modalClass.includes(STRICT_CLASS))

    const confirmNormal = withLockClass({ type: 'info' }, 'confirm')
    assert.equal(confirmNormal.modalClass, undefined)
    assert.equal(confirmNormal.closeOnClickModal, undefined)

    for (const [kind, opts] of [
      ['alert', { closeOnClickModal: true }],
      ['prompt', { type: 'warning', closeOnClickModal: true }],
      ['confirm', { type: 'error', confirmButtonClass: 'el-button--danger', closeOnClickModal: true }],
    ]) {
      const next = withLockClass(opts, kind)
      assert.equal(next.closeOnClickModal, true)
      assert.equal(next.modalClass, undefined)
    }

    const confirmNoCloseBtn = withLockClass({ type: 'warning', showClose: false }, 'confirm')
    assert.equal(confirmNoCloseBtn.closeOnPressEscape, false)
    assert.ok(confirmNoCloseBtn.modalClass.includes(NO_ESC_CLASS))

    const calls = []
    const fakeMessageBox = {
      alert: (...args) => calls.push(['alert', ...args]),
      confirm: (...args) => calls.push(['confirm', ...args]),
      prompt: (...args) => calls.push(['prompt', ...args]),
    }
    installDialogMaskLock(fakeMessageBox)
    installDialogMaskLock(fakeMessageBox)

    fakeMessageBox.prompt('请填写原因', '确认操作', { inputPattern: /\S+/ })
    fakeMessageBox.confirm('确认删除全部记录？', { type: 'warning' })
    fakeMessageBox.alert('系统维护通知', '提示')

    assert.equal(calls.length, 3)
    assert.equal(calls[0][3].closeOnClickModal, false)
    assert.ok(calls[0][3].modalClass.includes(DBLCLICK_CLASS))
    assert.equal(calls[1][2].closeOnClickModal, false)
    assert.ok(calls[1][2].modalClass.includes(STRICT_CLASS))
    assert.equal(calls[2][3].closeOnClickModal, false)
    assert.ok(calls[2][3].modalClass.includes(STRICT_CLASS))
    assert.ok(calls[2][3].modalClass.includes(NO_ESC_CLASS))
  } finally {
    restore()
  }
})

test('P2 #5: ≤24px 快速双击关闭 vs >24px 远距点击重置窗口不关闭，兼容无坐标合成点击', () => {
  const { body, restore } = installMockDom()
  try {
    const overlay = createMockElement('div', {
      classes: ['el-overlay', LOCK_CLASS, DBLCLICK_CLASS],
    })
    const panel = createMockElement('div', { classes: ['el-dialog'] })
    overlay.appendChild(panel)
    body.appendChild(overlay)
    bindOverlay(overlay)

    let closed = 0
    registerDialogMaskCloseHandler(overlay, () => {
      closed++
    })

    overlay.dispatch('pointerdown', { target: overlay, clientX: 100, clientY: 100 })
    overlay.dispatch('click', { target: overlay, clientX: 100, clientY: 100, detail: 1 })
    assert.equal(closed, 0)
    assert.equal(overlay.classList.contains('dialog-shaking'), true)

    overlay.dispatch('pointerdown', { target: overlay, clientX: 125, clientY: 100 })
    overlay.dispatch('click', { target: overlay, clientX: 125, clientY: 100, detail: 1 })
    assert.equal(closed, 0)
    assert.equal(overlay.classList.contains('dialog-shaking'), true)

    overlay.dispatch('pointerdown', { target: overlay, clientX: 149, clientY: 100 })
    overlay.dispatch('click', { target: overlay, clientX: 149, clientY: 100, detail: 2 })
    assert.equal(closed, 1)
    assert.equal(overlay.classList.contains('dialog-shaking'), false)

    overlay.dispatch('click', { target: overlay, clientX: 0, clientY: 0, detail: 0 })
    assert.equal(closed, 1)
    overlay.dispatch('click', { target: overlay, clientX: 0, clientY: 0, detail: 0 })
    assert.equal(closed, 2)
  } finally {
    restore()
  }
})

test('P2 #5: 面板内 pointerdown 立即 disarm + 拖选防误触 + 切入强锁清空 armed', () => {
  const { body, restore } = installMockDom()
  try {
    const overlay = createMockElement('div', {
      classes: ['el-overlay', LOCK_CLASS, DBLCLICK_CLASS],
    })
    const panel = createMockElement('div', { attrs: { 'data-mask-lock-panel': '' } })
    const innerBtn = createMockElement('button')
    panel.appendChild(innerBtn)
    overlay.appendChild(panel)
    body.appendChild(overlay)
    bindOverlay(overlay)

    let closed = 0
    registerDialogMaskCloseHandler(overlay, () => {
      closed++
    })

    overlay.dispatch('pointerdown', { target: overlay, clientX: 80, clientY: 80 })
    overlay.dispatch('click', { target: overlay, clientX: 80, clientY: 80, detail: 1 })
    assert.equal(closed, 0)

    overlay.dispatch('pointerdown', { target: innerBtn, clientX: 200, clientY: 200 })

    overlay.classList.remove('dialog-shaking')
    overlay.dispatch('click', { target: overlay, clientX: 80, clientY: 80, detail: 1 })
    assert.equal(closed, 0)
    assert.equal(overlay.classList.contains('dialog-shaking'), false)

    overlay.dispatch('pointerdown', { target: overlay, clientX: 80, clientY: 80 })
    overlay.dispatch('click', { target: overlay, clientX: 80, clientY: 80, detail: 1 })
    assert.equal(closed, 0)
    assert.equal(overlay.classList.contains('dialog-shaking'), true)

    overlay.classList.add(STRICT_CLASS)
    syncOverlayState(overlay)
    const hint = overlay.querySelector('.dialog-mask-lock-hint')
    assert.equal(hint.textContent, DIALOG_MASK_LOCK_HINT)

    overlay.classList.remove(STRICT_CLASS)
    syncOverlayState(overlay)
    assert.equal(hint.textContent, DIALOG_MASK_DBLCLICK_HINT)

    overlay.dispatch('pointerdown', { target: overlay, clientX: 80, clientY: 80 })
    overlay.dispatch('click', { target: overlay, clientX: 80, clientY: 80, detail: 1 })
    assert.equal(closed, 0)

    overlay.dispatch('pointerdown', { target: overlay, clientX: 82, clientY: 82 })
    overlay.dispatch('click', { target: overlay, clientX: 82, clientY: 82, detail: 2 })
    assert.equal(closed, 1)
  } finally {
    restore()
  }
})

test('P3 #10: Escape 在顶层 dialog-mask-lock-no-esc overlay 上触发 400ms 抖动与提示高亮，且尊重打开中 popper', async () => {
  const { body, mockWindow, restore } = installMockDom()
  try {
    installDialogMaskLock(null)
    assert.equal(mockWindow.listenerCount('keydown', true), 1)

    const lower = createMockElement('div', {
      classes: ['el-overlay', LOCK_CLASS, STRICT_CLASS, NO_ESC_CLASS],
      style: { zIndex: '2001' },
    })
    const upper = createMockElement('div', {
      classes: ['el-overlay', LOCK_CLASS, STRICT_CLASS, NO_ESC_CLASS],
      style: { zIndex: '2005' },
    })
    body.appendChild(lower)
    body.appendChild(upper)
    bindOverlay(lower)
    bindOverlay(upper)

    const dropdown = createMockElement('div', { classes: ['el-popper', 'el-select-dropdown'] })
    body.appendChild(dropdown)
    assert.equal(handleEscapeKeydown({ key: 'Escape' }), false)
    assert.equal(upper.classList.contains('dialog-shaking'), false)

    dropdown.style.display = 'none'

    mockWindow.dispatchKeydown({ key: 'Escape', repeat: false, defaultPrevented: false })
    const upperHint = upper.querySelector('.dialog-mask-lock-hint')
    assert.equal(upper.classList.contains('dialog-shaking'), true)
    assert.equal(upperHint.classList.contains('is-active'), true)
    assert.equal(lower.classList.contains('dialog-shaking'), false)

    upper.style.display = 'none'
    mockWindow.dispatchKeydown({ key: 'Escape', repeat: false, defaultPrevented: false })
    const lowerHint = lower.querySelector('.dialog-mask-lock-hint')
    assert.equal(lower.classList.contains('dialog-shaking'), true)
    assert.equal(lowerHint.classList.contains('is-active'), true)

    await wait(440)
    assert.equal(upper.classList.contains('dialog-shaking'), false)
    assert.equal(upperHint.classList.contains('is-active'), false)
    assert.equal(lower.classList.contains('dialog-shaking'), false)
    assert.equal(lowerHint.classList.contains('is-active'), false)
  } finally {
    restore()
  }
})

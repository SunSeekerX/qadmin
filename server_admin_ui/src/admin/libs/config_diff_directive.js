// v-config-diff 指令: 基于 watchEffect 响应 useConfigDiff 的三态(非默认 / 待保存 / 异常),
// 自动给容器内带 [data-config-key] 的表单项/控件同步 .is-config-non-default / .is-config-pending / .is-config-error,
// 并在待保存态自动挂载可点击的「待保存 ↺」单行还原胶囊(.config-revert-pill).
//
// 用法:
//   <el-form v-config-diff="diff">
//     <el-form-item label="排序" data-config-key="sort">...</el-form-item>
//     <el-form-item label="代理" data-config-key="proxyMode,proxyGroupId">...</el-form-item>
//   </el-form>
//   或带前缀(用于嵌套子编辑器):
//   <div v-config-diff="{ diff, prefix: 'extra.usageSchedule' }">
import { shallowRef, unref, watchEffect } from 'vue'

const CLASS_NAME = 'is-config-non-default'
const PENDING_CLASS = 'is-config-pending'
const ERROR_CLASS = 'is-config-error'
const ROOT_ATTR = 'data-config-diff-root'
const PILL_ATTR = 'data-config-revert-pill'
const EXCLUDE_ANCESTOR = '.vt-root, .el-table, .el-pagination, [data-config-ignore]'
const stateMap = new WeakMap()

const resolveBinding = (raw) => {
  if (!raw) return { diff: null, prefix: '' }
  if (typeof raw === 'object' && !('modifiedKeys' in raw) && !('isModified' in raw) && 'diff' in raw) {
    return { diff: raw.diff ?? null, prefix: raw.prefix ? String(raw.prefix).replace(/\.$/, '') : '' }
  }
  return { diff: raw, prefix: '' }
}

const resolveFullKeys = (node, prefix) => {
  const rawKeys = node.getAttribute('data-config-key')
  if (!rawKeys) return []
  return rawKeys
    .split(',')
    .map((item) => item.trim())
    .filter(Boolean)
    .map((key) => (prefix && !key.startsWith(`${prefix}.`) && key !== prefix ? `${prefix}.${key}` : key))
}

const isKeyModified = (diff, key) => {
  if (!diff || !key) return false
  if (typeof diff.isModified === 'function') return Boolean(diff.isModified(key))
  const set = unref(diff.modifiedKeys ?? diff)
  if (set instanceof Set) return set.has(key)
  if (Array.isArray(set)) return set.includes(key)
  return false
}

const isKeyPending = (diff, key) => {
  if (!diff || !key) return false
  if (typeof diff.isPending === 'function') return Boolean(diff.isPending(key))
  const set = unref(diff.pendingKeys)
  if (set instanceof Set) return set.has(key)
  if (Array.isArray(set)) return set.includes(key)
  return false
}

const isKeyError = (diff, key) => {
  if (!diff || !key) return false
  if (typeof diff.isError === 'function') return Boolean(diff.isError(key))
  const set = unref(diff.errorKeys)
  if (set instanceof Set) return set.has(key)
  if (Array.isArray(set)) return set.includes(key)
  return false
}

const ownedControl = (node, attr) => Array.from(node.querySelectorAll(`[${attr}]`))
  .find((child) => child.closest('[data-config-key]') === node)

const syncFieldError = (node, message) => {
  let note = ownedControl(node, 'data-config-error-note')
  if (!message) {
    note?.remove()
    return
  }
  if (!note) {
    note = document.createElement('span')
    note.setAttribute('data-config-error-note', '')
    note.setAttribute('role', 'alert')
    note.className = 'config-error-note'
    const content = node.querySelector(':scope > .el-form-item__content') ?? node
    content.appendChild(note)
  }
  if (note.textContent !== message) note.textContent = message
}

const removeRevertPill = (node) => {
  const existing = ownedControl(node, PILL_ATTR)
  if (existing) existing.remove()
}

const resolvePillHost = (node) => {
  if (node.classList.contains('el-form-item')) {
    const isTopLabel =
      node.classList.contains('el-form-item--label-top') ||
      Boolean(node.closest('.el-form--label-top'))
    if (isTopLabel) {
      const label = node.querySelector(':scope > .el-form-item__label, :scope > .el-form-item__label-wrap > .el-form-item__label')
      if (label) return label
    }
    const content = node.querySelector(':scope > .el-form-item__content')
    if (content) return content
  }
  const customLabel = node.querySelector(':scope > .config-field__label, :scope > .setting-row__title')
  return customLabel || node
}

const syncRevertPill = (node, diff, pendingKeys) => {
  const revertible =
    pendingKeys.length > 0 &&
    typeof diff?.revertKey === 'function' &&
    pendingKeys.some((key) => diff.canRevert?.(key) !== false)

  if (!revertible) {
    removeRevertPill(node)
    return
  }

  let pill = ownedControl(node, PILL_ATTR)
  if (!pill) {
    pill = document.createElement('button')
    pill.type = 'button'
    pill.className = 'config-revert-pill'
    pill.setAttribute(PILL_ATTR, '1')
    pill.title = '还原该项到未修改前的值'
    pill.textContent = '待保存 ↺'
    pill.addEventListener('pointerdown', (event) => {
      event.preventDefault()
      event.stopPropagation()
    })
    pill.addEventListener('click', (event) => {
      event.preventDefault()
      event.stopPropagation()
      const keys = (pill.dataset.configRevertKeys || '').split(',').filter(Boolean)
      const currentDiff = pill._configDiffRef
      if (!currentDiff || typeof currentDiff.revertKey !== 'function' || currentDiff.locked?.() || pill.closest('[inert]')) return
      for (const key of keys) {
        currentDiff.revertKey(key)
      }
    })
    const host = resolvePillHost(node)
    host.appendChild(pill)
  }
  pill.disabled = Boolean(diff.locked?.() || node.closest('[inert]'))
  pill.dataset.configRevertKeys = pendingKeys.join(',')
  pill._configDiffRef = diff
}

const applyNode = (node, diff, prefix, rootEl) => {
  // 嵌套子编辑器自带独立 v-config-diff 时, 外层指令不越界覆盖其后代节点
  const ownerRoot = node.closest(`[${ROOT_ATTR}]`)
  if (ownerRoot && ownerRoot !== rootEl) return
  const closestExcluded = node.closest(EXCLUDE_ANCESTOR)
  if (closestExcluded && closestExcluded !== rootEl && rootEl.contains(closestExcluded)) {
    node.classList.remove(CLASS_NAME, PENDING_CLASS, ERROR_CLASS)
    removeRevertPill(node)
    syncFieldError(node, '')
    return
  }
  const fullKeys = resolveFullKeys(node, prefix)
  if (!fullKeys.length) {
    node.classList.remove(CLASS_NAME, PENDING_CLASS, ERROR_CLASS)
    removeRevertPill(node)
    return
  }
  const active = fullKeys.some((key) => isKeyModified(diff, key))
  const pendingList = fullKeys.filter((key) => isKeyPending(diff, key))
  const pending = pendingList.length > 0
  const hasErr =
    node.classList.contains('is-error') || fullKeys.some((key) => isKeyError(diff, key))

  node.classList.toggle(CLASS_NAME, active)
  node.classList.toggle(ERROR_CLASS, hasErr)
  node.classList.toggle(PENDING_CLASS, !hasErr && pending)
  syncRevertPill(node, diff, pendingList)
  syncFieldError(node, fullKeys.map((key) => diff?.errorOf?.(key)).find(Boolean))
}

const syncSubtree = (el, rawBinding, state) => {
  const { diff, prefix } = resolveBinding(rawBinding)
  // 读取响应式集合以确保即使当前子树尚无 [data-config-key] 节点也会建立响应式依赖
  if (diff && typeof diff === 'object') {
    if ('modifiedKeys' in diff) void unref(diff.modifiedKeys)
    if ('pendingKeys' in diff) void unref(diff.pendingKeys)
    if ('errorKeys' in diff) void unref(diff.errorKeys)
  }
  if (state) state.applying = true
  try {
    if (el.hasAttribute?.('data-config-key')) {
      applyNode(el, diff, prefix, el)
    }
    const nodes = el.querySelectorAll?.('[data-config-key]') ?? []
    for (const node of nodes) {
      applyNode(node, diff, prefix, el)
    }
  } finally {
    if (state?.observer) state.observer.takeRecords()
    if (state) state.applying = false
  }
}

const captureBeforeUserEdit = (el, state, event) => {
  const target = event.target
  if (!target || typeof target.closest !== 'function') return
  if (target.closest(`[${PILL_ATTR}]`)) return
  const node = target.closest('[data-config-key]')
  if (!node || !el.contains(node)) return
  const ownerRoot = node.closest(`[${ROOT_ATTR}]`)
  if (ownerRoot && ownerRoot !== el) return
  const closestExcluded = node.closest(EXCLUDE_ANCESTOR)
  if (closestExcluded && closestExcluded !== el && el.contains(closestExcluded)) return

  const { diff, prefix } = resolveBinding(state.bindingRef.value)
  if (!diff || typeof diff.captureBaselineIfNeeded !== 'function') return
  const fullKeys = resolveFullKeys(node, prefix)
  for (const fullKey of fullKeys) {
    diff.captureBaselineIfNeeded(fullKey)
  }
}

export const configDiffDirective = {
  mounted(el, binding) {
    el.setAttribute(ROOT_ATTR, '')
    const bindingRef = shallowRef(binding.value)
    const state = { stop: null, bindingRef, applying: false, observer: null, cleanup: null }

    const onInteract = (event) => captureBeforeUserEdit(el, state, event)
    el.addEventListener('pointerdown', onInteract, true)
    el.addEventListener('focusin', onInteract, true)
    el.addEventListener('keydown', onInteract, true)

    let observer = null
    if (typeof MutationObserver !== 'undefined') {
      observer = new MutationObserver((mutations) => {
        if (state.applying) return
        const hasErrorClassMutation = mutations.some(
          (m) =>
            m.type === 'attributes' &&
            m.attributeName === 'class' &&
            m.target instanceof Element &&
            m.target.hasAttribute('data-config-key'),
        )
        if (hasErrorClassMutation) {
          syncSubtree(el, state.bindingRef.value, state)
        }
      })
      observer.observe(el, {
        subtree: true,
        attributes: true,
        attributeFilter: ['class'],
      })
      state.observer = observer
    }

    state.stop = watchEffect(() => {
      syncSubtree(el, bindingRef.value, state)
    })
    state.cleanup = () => {
      state.stop?.()
      observer?.disconnect()
      el.removeEventListener('pointerdown', onInteract, true)
      el.removeEventListener('focusin', onInteract, true)
      el.removeEventListener('keydown', onInteract, true)
    }
    stateMap.set(el, state)
  },
  updated(el, binding) {
    const state = stateMap.get(el)
    if (!state) return
    el.setAttribute(ROOT_ATTR, '')
    state.bindingRef.value = binding.value
    syncSubtree(el, binding.value, state)
  },
  unmounted(el) {
    el.removeAttribute(ROOT_ATTR)
    const state = stateMap.get(el)
    if (state) {
      state.cleanup?.()
      stateMap.delete(el)
    }
  },
}

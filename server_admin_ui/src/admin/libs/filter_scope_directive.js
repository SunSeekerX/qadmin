// 管理后台筛选作用域指令 (v-filter-scope):
// 自动识别容器内 EP 筛选控件的生效态/待应用态、为无外置 label 的下拉框补全框内短前缀,
// 并联动「清除/重置 (N)」计数徽标与搜索按钮待应用提示.
// 规则: 显式绑定了 data-filter-state 的控件(如 useActiveFilters)完全以显式状态为准, 指令仅汇总计数不覆写.
import * as filterState from '@/shared/libs/filter_state.js'

const RESET_LABELS = new Set(['重置', '清除', '清空', '清空筛选', '重置筛选'])
const SEARCH_LABELS = new Set(['搜索', '查询', '筛选'])
const CONTROL_SELECTOR =
  '.el-select, .el-select-v2, .el-date-editor, .el-input-number, .el-checkbox, .el-switch, .el-input'
const LAYOUT_COMP_NAMES = new Set([
  'ElForm',
  'ElFormItem',
  'ElRow',
  'ElCol',
  'ElSpace',
  'ElTooltip',
  'ElPopover',
  'ElPopconfirm',
  'ElDropdown',
  'ElConfigProvider',
  'ElScrollbar',
  'ElButton',
  'ElIcon',
  'ElCheckboxGroup',
  'ElRadioGroup',
  'AdminFilterBar',
  'XbybFilterBar',
  'Transition',
  'KeepAlive',
])

const hasOwn = (obj, key) => obj != null && Object.prototype.hasOwnProperty.call(obj, key)
const hasEventHandler = (handler) => typeof handler === 'function' || (Array.isArray(handler) && handler.some(hasEventHandler))

const setAttrIfChanged = (el, name, val) => {
  if (el.getAttribute(name) !== val) el.setAttribute(name, val)
}

const removeAttrIfPresent = (el, name) => {
  if (el.hasAttribute(name)) el.removeAttribute(name)
}

const toggleClassIfChanged = (el, cls, force) => {
  const want = Boolean(force)
  if (el.classList.contains(cls) !== want) el.classList.toggle(cls, want)
}

const setCssVarIfChanged = (el, prop, val) => {
  if (el.style.getPropertyValue(prop) !== val) el.style.setProperty(prop, val)
}

const removeCssVarIfPresent = (el, prop) => {
  if (el.style.getPropertyValue(prop)) el.style.removeProperty(prop)
}

const isIgnored = (el) => {
  if (!el || el.nodeType !== 1) return true
  if (el.hasAttribute('data-filter-ignore') || el.closest('[data-filter-ignore]')) return true
  if (el.closest('.el-pagination, .el-table, .vt-root, .el-popper, .el-dialog__footer')) return true
  if (el.classList.contains('is-disabled')) return true
  return false
}

const hasExternalFormLabel = (el) => {
  const formItem = el.closest('.el-form-item')
  if (!formItem) return false
  const label = formItem.querySelector(':scope > .el-form-item__label, :scope > .el-form-item__label-wrap .el-form-item__label')
  return Boolean(label && label.textContent.trim())
}

const findControlDomEl = (node) => {
  if (!node || typeof node !== 'object') return null
  if (node.el && node.el.nodeType === 1) {
    if (node.el.matches(CONTROL_SELECTOR)) return node.el
    const nested = node.el.querySelector(CONTROL_SELECTOR)
    if (nested) return nested
  }
  if (node.component?.subTree) {
    const hit = findControlDomEl(node.component.subTree)
    if (hit) return hit
  }
  if (Array.isArray(node.children)) {
    for (const child of node.children) {
      const hit = findControlDomEl(child)
      if (hit) return hit
    }
  }
  return null
}

const findFirstPlaceholderInSubTree = (node) => {
  if (!node || typeof node !== 'object') return ''
  if (node.component) {
    const p = node.component.props?.placeholder ?? node.component.vnode?.props?.placeholder
    if (typeof p === 'string' && p.trim()) return p.trim()
    if (node.component.subTree) {
      const hit = findFirstPlaceholderInSubTree(node.component.subTree)
      if (hit) return hit
    }
  }
  if (Array.isArray(node.children)) {
    for (const child of node.children) {
      const hit = findFirstPlaceholderInSubTree(child)
      if (hit) return hit
    }
  }
  return ''
}

// 遍历指令挂载点下的 Vue VNode 子树, 为每个 EP/自定义筛选控件采集真实 modelValue、placeholder 与事件绑定(@change/@clear/@keyup).
const collectControlMeta = (rootVNode) => {
  const map = new Map()
  if (!rootVNode) return map

  const walk = (node, depth = 0) => {
    if (!node || typeof node !== 'object' || depth > 40) return
    if (node.component) {
      const comp = node.component
      const name = comp.type?.name || comp.type?.__name || ''
      const rawProps = comp.vnode?.props || {}
      const resolvedProps = comp.props || {}
      const rootEl = comp.subTree?.el
      const isGroupContainer =
        rootEl?.nodeType === 1 &&
        (rootEl.classList.contains('el-checkbox-group') || rootEl.classList.contains('el-radio-group'))
      const isModelControl =
        !LAYOUT_COMP_NAMES.has(name) &&
        !isGroupContainer &&
        (hasOwn(rawProps, 'modelValue') || hasOwn(rawProps, 'onUpdate:modelValue'))

      if (isModelControl) {
        const domEl = findControlDomEl(comp.subTree)
        if (domEl && !map.has(domEl)) {
          const hasModelValue = hasOwn(rawProps, 'modelValue') || hasOwn(resolvedProps, 'modelValue')
          const modelValue = hasOwn(resolvedProps, 'modelValue') ? resolvedProps.modelValue : rawProps.modelValue
          const rawPlaceholder =
            typeof resolvedProps.placeholder === 'string' && resolvedProps.placeholder.trim()
              ? resolvedProps.placeholder.trim()
              : typeof rawProps.placeholder === 'string' && rawProps.placeholder.trim()
                ? rawProps.placeholder.trim()
                : findFirstPlaceholderInSubTree(comp.subTree)
          map.set(domEl, {
            hasModelValue,
            modelValue,
            placeholder: rawPlaceholder,
            hasOnChange: hasEventHandler(rawProps.onChange),
            hasOnClear: hasEventHandler(rawProps.onClear),
            hasOnEnter: hasEventHandler(rawProps.onKeyup) || hasEventHandler(rawProps.onKeydown),
            hasOnInput: hasEventHandler(rawProps.onInput),
          })
        }
      }
      if (comp.subTree) walk(comp.subTree, depth + 1)
      return
    }
    if (Array.isArray(node.children)) {
      for (const child of node.children) walk(child, depth + 1)
    }
  }

  walk(rootVNode, 0)
  return map
}

const setAutoPrefix = (el, prefix) => {
  if (prefix) {
    setAttrIfChanged(el, 'data-filter-prefix', prefix)
    setCssVarIfChanged(el, '--filter-prefix-label', filterState.toCssQuoted(`${prefix}:`))
    setCssVarIfChanged(el, '--filter-prefix-bump', `${filterState.estimatePrefixBumpEm(prefix)}em`)
    el._filterAutoPrefix = true
  } else if (el._filterAutoPrefix) {
    removeAttrIfPresent(el, 'data-filter-prefix')
    removeCssVarIfPresent(el, '--filter-prefix-label')
    removeCssVarIfPresent(el, '--filter-prefix-bump')
    el._filterAutoPrefix = false
  }
}

const applyStateClass = (el, state) => {
  toggleClassIfChanged(el, 'is-filter-active', state === 'active')
  toggleClassIfChanged(el, 'is-filter-pending', state === 'pending')
}

const isScopeManual = (opts, scopeHasSearchBtn) =>
  opts.manual === true || (opts.manual === 'auto' && scopeHasSearchBtn)

const isControlManual = (el, meta, opts, scopeHasSearchBtn, isInputLike) => {
  if (el.hasAttribute('data-filter-immediate') || el.closest('[data-filter-immediate]') != null) return false
  if (el.hasAttribute('data-filter-manual') || el.closest('[data-filter-manual]') != null) return true
  if (!isScopeManual(opts, scopeHasSearchBtn)) return false
  if (isInputLike) return true
  // 在手动搜索作用域内, 未绑定 @change 的下拉/日期/勾选框同样需点搜索后生效
  return !meta?.hasOnChange
}

const resolveSelectPrefix = (selectEl, meta) => {
  if (selectEl.getAttribute('data-filter-prefix') === 'false') return ''
  if (!selectEl._filterAutoPrefix) {
    const explicit = selectEl.getAttribute('data-filter-prefix')
    if (explicit) return explicit.trim()
  }
  if (hasExternalFormLabel(selectEl)) return ''
  const raw =
    selectEl.getAttribute('data-filter-label') ||
    selectEl.getAttribute('aria-label') ||
    selectEl.querySelector('input[aria-label]')?.getAttribute('aria-label') ||
    meta?.placeholder ||
    selectEl._filterIdlePlaceholder ||
    selectEl.querySelector('input[placeholder]')?.getAttribute('placeholder') ||
    ''
  return filterState.normalizeFilterPrefix(raw)
}

const readSelectSnapshot = (selectEl, meta) => {
  const hasTags = Boolean(selectEl.querySelector('.el-select__selection .el-tag'))
  const ph = selectEl.querySelector('.el-select__selected-item.el-select__placeholder')
  const phText = ph ? ph.textContent.trim() : ''
  const isTransparent = Boolean(ph && ph.classList.contains('is-transparent'))
  const isOpenOrFocused = Boolean(
    selectEl.querySelector('input[aria-expanded="true"]') || selectEl.querySelector('.el-select__wrapper.is-focused'),
  )
  const defaultAttr = selectEl.getAttribute('data-filter-default')

  // 仅在真正未选中且未展开时缓存占位文案, 避免展开态下 is-transparent 把已选选项名称错存成维度前缀
  if (meta?.placeholder) {
    selectEl._filterIdlePlaceholder = meta.placeholder
  } else if (isTransparent && !isOpenOrFocused && phText && !selectEl._filterIdlePlaceholder) {
    selectEl._filterIdlePlaceholder = phText
  }

  if (meta?.hasModelValue) {
    const currentVal = meta.modelValue
    const displayText = hasTags ? '' : isTransparent && filterState.isSelectValueEmpty(currentVal) ? '' : phText
    const hasActiveValue = !filterState.isSelectValueUnfiltered(currentVal, displayText, defaultAttr)
    if (!hasActiveValue && displayText && !selectEl._filterIdlePlaceholder && !isOpenOrFocused) {
      selectEl._filterIdlePlaceholder = displayText
    }
    return {
      currentVal,
      hasActiveValue,
      selectedText: hasActiveValue ? displayText : '',
    }
  }

  // 纯 DOM 兜底(无 Vue 组件实例)
  if (hasTags) {
    const tags = [...selectEl.querySelectorAll('.el-select__selection .el-tag')].map((tag) => tag.textContent.trim())
    return { currentVal: tags, hasActiveValue: true, selectedText: '' }
  }
  if (!ph) return { currentVal: '', hasActiveValue: false, selectedText: '' }
  if (isTransparent && !isOpenOrFocused) {
    return { currentVal: '', hasActiveValue: false, selectedText: '' }
  }
  if (!phText || (defaultAttr != null ? phText === defaultAttr : filterState.isDefaultAllLabel(phText))) {
    if (phText && !selectEl._filterIdlePlaceholder && !isOpenOrFocused) selectEl._filterIdlePlaceholder = phText
    return { currentVal: '', hasActiveValue: false, selectedText: '' }
  }
  return { currentVal: phText, hasActiveValue: true, selectedText: phText }
}

const evaluateSelect = (selectEl, meta, opts, scopeHasSearchBtn) => {
  const { currentVal, hasActiveValue, selectedText } = readSelectSnapshot(selectEl, meta)
  const isManual = isControlManual(selectEl, meta, opts, scopeHasSearchBtn, false)
  let state = hasActiveValue ? 'active' : 'idle'

  if (isManual) {
    if (selectEl._filterAppliedVal === undefined) {
      selectEl._filterAppliedVal = filterState.cloneFilterValue(currentVal)
    }
    if (!filterState.isSelectValueEqual(currentVal, selectEl._filterAppliedVal)) {
      state = 'pending'
    }
  }

  applyStateClass(selectEl, state)
  if (opts.autoPrefix !== false) {
    const alreadyPrefixed = /^[^:：]{1,8}[:：]/.test(selectedText)
    const prefix = hasActiveValue && !alreadyPrefixed ? resolveSelectPrefix(selectEl, meta) : ''
    if (selectEl._filterAutoPrefix || !selectEl.hasAttribute('data-filter-prefix')) {
      setAutoPrefix(selectEl, prefix)
    } else if (hasActiveValue) {
      const explicit = selectEl.getAttribute('data-filter-prefix')
      if (explicit && explicit !== 'false') {
        setCssVarIfChanged(selectEl, '--filter-prefix-label', filterState.toCssQuoted(`${explicit}:`))
        setCssVarIfChanged(selectEl, '--filter-prefix-bump', `${filterState.estimatePrefixBumpEm(explicit)}em`)
      }
    }
  }
  return state
}

const evaluateTextInput = (inputWrap, meta, opts, scopeHasSearchBtn) => {
  const input = inputWrap.querySelector('input.el-input__inner, textarea.el-textarea__inner')
  if (!input) return 'idle'
  const val = input.value.trim()
  const def = inputWrap.getAttribute('data-filter-default') ?? ''
  const isManual = isControlManual(inputWrap, meta, opts, scopeHasSearchBtn, true)

  if (isManual) {
    if (inputWrap._filterAppliedVal === undefined) {
      inputWrap._filterAppliedVal = val
    }
    if (val !== inputWrap._filterAppliedVal) {
      applyStateClass(inputWrap, 'pending')
      return 'pending'
    }
  }
  const active = val !== '' && val !== def
  const state = active ? 'active' : 'idle'
  applyStateClass(inputWrap, state)
  return state
}

const readDateSnapshot = (editorEl, meta) => {
  const inputs = [...editorEl.querySelectorAll('input')]
  const inputValues = inputs.map((i) => i.value.trim()).filter(Boolean)
  const domVal = inputValues.join(' ~ ')
  const currentVal = meta?.hasModelValue ? meta.modelValue : domVal
  const def = editorEl.getAttribute('data-filter-default')
  let hasActiveValue = meta?.hasModelValue ? !filterState.isSelectValueEmpty(currentVal) : inputValues.length > 0
  if (hasActiveValue && def != null) {
    if (filterState.isSelectValueEqual(currentVal, def) || domVal === def) hasActiveValue = false
  }
  return { currentVal, hasActiveValue }
}

const evaluateDateEditor = (editorEl, meta, opts, scopeHasSearchBtn) => {
  const { currentVal, hasActiveValue } = readDateSnapshot(editorEl, meta)
  const isManual = isControlManual(editorEl, meta, opts, scopeHasSearchBtn, false)
  let state = hasActiveValue ? 'active' : 'idle'

  if (isManual) {
    if (editorEl._filterAppliedVal === undefined) {
      editorEl._filterAppliedVal = filterState.cloneFilterValue(currentVal)
    }
    if (!filterState.isSelectValueEqual(currentVal, editorEl._filterAppliedVal)) {
      state = 'pending'
    }
  }

  applyStateClass(editorEl, state)
  return state
}

const evaluateInputNumber = (numEl, meta, opts, scopeHasSearchBtn) => {
  const input = numEl.querySelector('input.el-input__inner')
  if (!input) return 'idle'
  const val = input.value.trim()
  const explicitDef = numEl.getAttribute('data-filter-default')
  // 未声明默认值且挂载时已有预设数字(如"近 24 小时"), 记作页面默认态, 仅偏离时高亮
  if (explicitDef == null && numEl._filterInitialDefault === undefined) {
    numEl._filterInitialDefault = val
  }
  const def = explicitDef ?? numEl._filterInitialDefault ?? ''
  const isManual = isControlManual(numEl, meta, opts, scopeHasSearchBtn, true)
  if (isManual) {
    if (numEl._filterAppliedVal === undefined) numEl._filterAppliedVal = val
    if (val !== numEl._filterAppliedVal) {
      applyStateClass(numEl, 'pending')
      return 'pending'
    }
  }
  const active = val !== '' && val !== def
  const state = active ? 'active' : 'idle'
  applyStateClass(numEl, state)
  return state
}

const evaluateCheckbox = (cbEl, meta, opts, scopeHasSearchBtn) => {
  const checked = cbEl.classList.contains('is-checked')
  const defChecked = cbEl.getAttribute('data-filter-default') === 'true'
  const isManual = isControlManual(cbEl, meta, opts, scopeHasSearchBtn, false)
  let state = checked !== defChecked ? 'active' : 'idle'
  if (isManual) {
    if (cbEl._filterAppliedVal === undefined) cbEl._filterAppliedVal = checked
    if (checked !== cbEl._filterAppliedVal) state = 'pending'
  }
  applyStateClass(cbEl, state)
  return state
}

const evaluateSwitch = (swEl, meta, opts, scopeHasSearchBtn) => {
  if (!swEl.hasAttribute('data-filter-control')) return 'idle'
  const checked = swEl.classList.contains('is-checked')
  const defChecked = swEl.getAttribute('data-filter-default') === 'true'
  const isManual = isControlManual(swEl, meta, opts, scopeHasSearchBtn, false)
  let state = checked !== defChecked ? 'active' : 'idle'
  if (isManual) {
    if (swEl._filterAppliedVal === undefined) swEl._filterAppliedVal = checked
    if (checked !== swEl._filterAppliedVal) state = 'pending'
  }
  applyStateClass(swEl, state)
  return state
}

const findButtons = (root) => {
  const buttons = [...root.querySelectorAll('button.el-button')]
  const resetBtns = []
  const searchBtns = []
  for (const btn of buttons) {
    if (isIgnored(btn)) continue
    if (btn.closest('.el-dropdown')) continue
    const text = btn.textContent.replace(/\(\d+\)/g, '').trim()
    if (btn.hasAttribute('data-filter-reset')) {
      resetBtns.push(btn)
      continue
    }
    if (btn.hasAttribute('data-filter-search')) {
      searchBtns.push(btn)
      continue
    }
    const isSemanticAction =
      btn.classList.contains('el-button--primary') ||
      btn.classList.contains('el-button--danger') ||
      btn.classList.contains('el-button--success') ||
      btn.classList.contains('el-button--warning')
    if (!isSemanticAction && RESET_LABELS.has(text)) {
      resetBtns.push(btn)
    } else if (SEARCH_LABELS.has(text)) {
      searchBtns.push(btn)
    }
  }
  return { resetBtns, searchBtns }
}

const updateButtonBadges = (root, activeCount, pendingCount, opts) => {
  if (opts.autoButtonBadge === false) return
  const { resetBtns, searchBtns } = findButtons(root)
  const effectiveResetCount = opts.activeCount != null ? Number(opts.activeCount) : activeCount + pendingCount
  const effectivePendingCount = opts.pendingCount != null ? Number(opts.pendingCount) : pendingCount

  for (const btn of resetBtns) {
    toggleClassIfChanged(btn, 'filter-reset-btn', true)
    const hasFilters = effectiveResetCount > 0
    toggleClassIfChanged(btn, 'is-has-filters', hasFilters)
    const explicitCountInDom = /\(\d+\)/.test(btn.textContent) || btn.hasAttribute('data-filter-no-auto-count')
    if (hasFilters && !explicitCountInDom) {
      setAttrIfChanged(btn, 'data-filter-count', String(effectiveResetCount))
    } else {
      removeAttrIfPresent(btn, 'data-filter-count')
    }
  }

  for (const btn of searchBtns) {
    toggleClassIfChanged(btn, 'filter-search-btn', true)
    toggleClassIfChanged(btn, 'is-has-pending', effectivePendingCount > 0)
  }
}

const commitManualControls = (root, metaMap) => {
  for (const sel of root.querySelectorAll('.el-select, .el-select-v2')) {
    if (isIgnored(sel) || sel.hasAttribute('data-filter-state')) continue
    const { currentVal } = readSelectSnapshot(sel, metaMap?.get(sel))
    if (sel._filterAppliedVal !== undefined) sel._filterAppliedVal = filterState.cloneFilterValue(currentVal)
    if (sel._filterLastImmediateVal !== undefined) sel._filterLastImmediateVal = filterState.cloneFilterValue(currentVal)
  }
  for (const inputWrap of root.querySelectorAll('.el-input')) {
    if (isIgnored(inputWrap) || inputWrap.hasAttribute('data-filter-state')) continue
    if (inputWrap.closest('.el-select, .el-date-editor, .el-input-number, .el-cascader')) continue
    const input = inputWrap.querySelector('input.el-input__inner, textarea.el-textarea__inner')
    if (input && inputWrap._filterAppliedVal !== undefined) {
      inputWrap._filterAppliedVal = input.value.trim()
    }
  }
  for (const dt of root.querySelectorAll('.el-date-editor')) {
    if (isIgnored(dt) || dt.hasAttribute('data-filter-state')) continue
    const { currentVal } = readDateSnapshot(dt, metaMap?.get(dt))
    if (dt._filterAppliedVal !== undefined) dt._filterAppliedVal = filterState.cloneFilterValue(currentVal)
    if (dt._filterLastImmediateVal !== undefined) dt._filterLastImmediateVal = filterState.cloneFilterValue(currentVal)
  }
  for (const numEl of root.querySelectorAll('.el-input-number')) {
    if (isIgnored(numEl) || numEl.hasAttribute('data-filter-state')) continue
    const input = numEl.querySelector('input.el-input__inner')
    if (input && numEl._filterAppliedVal !== undefined) {
      numEl._filterAppliedVal = input.value.trim()
    }
  }
  for (const cb of root.querySelectorAll('.el-checkbox')) {
    if (isIgnored(cb) || cb.hasAttribute('data-filter-state') || cb.closest('.el-input__suffix, .el-input__prefix')) continue
    const checked = cb.classList.contains('is-checked')
    if (cb._filterAppliedVal !== undefined) cb._filterAppliedVal = checked
    if (cb._filterLastImmediateVal !== undefined) cb._filterLastImmediateVal = checked
  }
  for (const sw of root.querySelectorAll('.el-switch[data-filter-control]')) {
    if (isIgnored(sw) || sw.hasAttribute('data-filter-state')) continue
    const checked = sw.classList.contains('is-checked')
    if (sw._filterAppliedVal !== undefined) sw._filterAppliedVal = checked
    if (sw._filterLastImmediateVal !== undefined) sw._filterLastImmediateVal = checked
  }
}

// 侦测作用域内绑定了 @change 的即时控件(如下拉框 @change="search")是否变更, 用于未传 appliedKey 时自动同步同域手工输入框快照
const detectImmediateChange = (root, metaMap, opts, scopeHasSearchBtn) => {
  let changed = false
  const check = (ctrl, currentVal) => {
    const meta = metaMap.get(ctrl)
    if (!meta?.hasOnChange || isControlManual(ctrl, meta, opts, scopeHasSearchBtn, false)) return
    if (ctrl._filterLastImmediateVal !== undefined && !filterState.isSelectValueEqual(currentVal, ctrl._filterLastImmediateVal)) {
      changed = true
    }
    ctrl._filterLastImmediateVal = filterState.cloneFilterValue(currentVal)
  }
  for (const sel of root.querySelectorAll('.el-select, .el-select-v2')) {
    if (isIgnored(sel) || sel.hasAttribute('data-filter-state')) continue
    check(sel, readSelectSnapshot(sel, metaMap.get(sel)).currentVal)
  }
  for (const dt of root.querySelectorAll('.el-date-editor')) {
    if (isIgnored(dt) || dt.hasAttribute('data-filter-state')) continue
    check(dt, readDateSnapshot(dt, metaMap.get(dt)).currentVal)
  }
  for (const cb of root.querySelectorAll('.el-checkbox')) {
    if (isIgnored(cb) || cb.hasAttribute('data-filter-state') || cb.closest('.el-input__suffix, .el-input__prefix')) continue
    check(cb, cb.classList.contains('is-checked'))
  }
  for (const sw of root.querySelectorAll('.el-switch[data-filter-control]')) {
    if (isIgnored(sw) || sw.hasAttribute('data-filter-state')) continue
    check(sw, sw.classList.contains('is-checked'))
  }
  return changed
}

const scanScope = (root, scopeState) => {
  const { opts } = scopeState
  const metaMap = collectControlMeta(scopeState.rootVNode)
  scopeState.lastMetaMap = metaMap

  let activeCount = 0
  let pendingCount = 0
  const { searchBtns } = findButtons(root)
  const scopeHasSearchBtn = searchBtns.length > 0

  if (scopeState.pendingCommit) {
    scopeState.pendingCommit = false
    commitManualControls(root, metaMap)
  } else if (opts.appliedKey === undefined && isScopeManual(opts, scopeHasSearchBtn)) {
    if (detectImmediateChange(root, metaMap, opts, scopeHasSearchBtn)) {
      commitManualControls(root, metaMap)
    }
  }

  const countState = (state) => {
    if (state === 'active') activeCount += 1
    else if (state === 'pending') pendingCount += 1
  }

  // 显式托管控件(来自 useActiveFilters): 读取其 data-filter-state, 不覆写类名
  const handled = new WeakSet()
  for (const ctrl of root.querySelectorAll('[data-filter-state]')) {
    if (isIgnored(ctrl)) continue
    handled.add(ctrl)
    const st = ctrl.getAttribute('data-filter-state')
    if (st === 'active') activeCount += 1
    else if (st === 'pending') pendingCount += 1
  }

  // 自动识别 EP 下拉框(含虚拟化 el-select-v2)
  for (const sel of root.querySelectorAll('.el-select, .el-select-v2')) {
    if (handled.has(sel) || isIgnored(sel)) continue
    handled.add(sel)
    countState(evaluateSelect(sel, metaMap.get(sel), opts, scopeHasSearchBtn))
  }

  // 自动识别 EP 输入框(排除嵌套在 select / date-editor / input-number / cascader 内部的 input)
  for (const inp of root.querySelectorAll('.el-input')) {
    if (handled.has(inp) || isIgnored(inp)) continue
    if (inp.closest('.el-select, .el-date-editor, .el-input-number, .el-cascader')) continue
    handled.add(inp)
    countState(evaluateTextInput(inp, metaMap.get(inp), opts, scopeHasSearchBtn))
  }

  // 自动识别日期/时间范围选择器
  for (const dt of root.querySelectorAll('.el-date-editor')) {
    if (handled.has(dt) || isIgnored(dt)) continue
    handled.add(dt)
    countState(evaluateDateEditor(dt, metaMap.get(dt), opts, scopeHasSearchBtn))
  }

  // 自动识别数字框
  for (const num of root.querySelectorAll('.el-input-number')) {
    if (handled.has(num) || isIgnored(num)) continue
    handled.add(num)
    countState(evaluateInputNumber(num, metaMap.get(num), opts, scopeHasSearchBtn))
  }

  // 自动识别筛选复选框 / 显式标记的开关
  for (const cb of root.querySelectorAll('.el-checkbox')) {
    if (handled.has(cb) || isIgnored(cb) || cb.closest('.el-input__suffix, .el-input__prefix')) continue
    handled.add(cb)
    countState(evaluateCheckbox(cb, metaMap.get(cb), opts, scopeHasSearchBtn))
  }
  for (const sw of root.querySelectorAll('.el-switch[data-filter-control]')) {
    if (handled.has(sw) || isIgnored(sw)) continue
    handled.add(sw)
    countState(evaluateSwitch(sw, metaMap.get(sw), opts, scopeHasSearchBtn))
  }

  updateButtonBadges(root, activeCount, pendingCount, opts)
  if (typeof opts.onCount === 'function') {
    opts.onCount({ activeCount, pendingCount })
  }
}

const parseOptions = (value) => {
  if (!value || typeof value !== 'object') return {}
  return value
}

export const filterScopeDirective = {
  mounted(el, binding, vnode) {
    const state = {
      opts: parseOptions(binding.value),
      rootVNode: vnode,
      lastMetaMap: null,
      rafId: 0,
      commitTimerId: 0,
      scanning: false,
      pendingCommit: false,
      lastAppliedKey: binding.value?.appliedKey,
    }

    const scheduleScan = () => {
      if (state.rafId) return
      state.rafId = requestAnimationFrame(() => {
        state.rafId = 0
        if (!el.isConnected) return
        state.scanning = true
        try {
          scanScope(el, state)
        } finally {
          // 同步排空本轮扫描自身产生的 DOM 变更记录, 防止 MutationObserver 微任务回调自激循环
          observer.takeRecords()
          state.scanning = false
        }
      })
    }

    const commitSoon = () => {
      if (state.commitTimerId) clearTimeout(state.commitTimerId)
      state.commitTimerId = setTimeout(() => {
        state.commitTimerId = 0
        if (!el.isConnected) return
        state.pendingCommit = true
        scheduleScan()
      }, 0)
    }

    const onInputOrChange = () => scheduleScan()
    const onSubmit = () => {
      if (state.opts.appliedKey === undefined) commitSoon()
      else scheduleScan()
    }
    const onKeydown = (e) => {
      if (e.key !== 'Enter' || !e.target?.matches?.('input.el-input__inner')) return
      if (e.target.closest('.el-date-editor, .el-select')) return
      if (state.opts.appliedKey !== undefined) {
        scheduleScan()
        return
      }
      const inputWrap = e.target.closest('.el-input')
      const meta = inputWrap ? state.lastMetaMap?.get(inputWrap) : null
      if (meta?.hasOnEnter || Boolean(e.target.closest('form'))) {
        commitSoon()
      }
    }
    const onClick = (e) => {
      if (e.target?.closest?.('.el-input__clear')) {
        // 仅当输入框自身显式绑定了 @clear(且未由 appliedKey 托管)才提交快照, 避免普通 clearable 误把草稿标成已生效
        const inputWrap = e.target.closest('.el-input')
        if (
          state.opts.appliedKey === undefined &&
          inputWrap &&
          !inputWrap.closest('.el-select, .el-date-editor, .el-input-number, .el-cascader')
        ) {
          const meta = state.lastMetaMap?.get(inputWrap)
          if (meta?.hasOnClear) {
            commitSoon()
            return
          }
        }
        scheduleScan()
        return
      }
      const btn = e.target?.closest?.('button.el-button')
      if (!btn || !el.contains(btn)) return
      const text = btn.textContent.replace(/\(\d+\)/g, '').trim()
      if (
        btn.hasAttribute('data-filter-search') ||
        btn.hasAttribute('data-filter-reset') ||
        SEARCH_LABELS.has(text) ||
        RESET_LABELS.has(text)
      ) {
        if (state.opts.appliedKey === undefined) commitSoon()
        else scheduleScan()
      }
    }

    const observer = new MutationObserver(() => {
      if (state.scanning) return
      scheduleScan()
    })
    observer.observe(el, {
      subtree: true,
      childList: true,
      characterData: true,
      attributes: true,
      attributeFilter: ['class', 'data-filter-state', 'data-filter-prefix', 'data-filter-default'],
    })

    el.addEventListener('input', onInputOrChange, true)
    el.addEventListener('change', onInputOrChange, true)
    el.addEventListener('submit', onSubmit, true)
    el.addEventListener('keydown', onKeydown, true)
    el.addEventListener('click', onClick, true)

    el._filterScopeState = {
      state,
      observer,
      scheduleScan,
      commitSoon,
      cleanup() {
        if (state.rafId) cancelAnimationFrame(state.rafId)
        if (state.commitTimerId) clearTimeout(state.commitTimerId)
        observer.disconnect()
        el.removeEventListener('input', onInputOrChange, true)
        el.removeEventListener('change', onInputOrChange, true)
        el.removeEventListener('submit', onSubmit, true)
        el.removeEventListener('keydown', onKeydown, true)
        el.removeEventListener('click', onClick, true)
      },
    }

    scheduleScan()
  },

  updated(el, binding, vnode) {
    const ctx = el._filterScopeState
    if (!ctx) return
    ctx.state.rootVNode = vnode
    ctx.state.opts = parseOptions(binding.value)
    if (binding.value?.appliedKey !== undefined && binding.value.appliedKey !== ctx.state.lastAppliedKey) {
      ctx.state.lastAppliedKey = binding.value.appliedKey
      ctx.state.pendingCommit = true
    }
    ctx.scheduleScan()
  },

  unmounted(el) {
    el._filterScopeState?.cleanup()
    delete el._filterScopeState
  },
}

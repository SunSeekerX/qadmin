// 管理后台筛选作用域指令 (v-filter-scope):
// 自动识别容器内 EP 筛选控件的生效态/待应用态、为无外置 label 的下拉框补全框内短前缀,
// 并联动「清除/重置 (N)」计数徽标与搜索按钮待应用提示.
// 规则: 显式绑定了 data-filter-state 的控件(如 useActiveFilters)完全以显式状态为准, 指令仅汇总计数不覆写.
import * as filterState from '@/shared/libs/filter_state.js'
import {
  RESET_LABELS,
  SEARCH_LABELS,
  collectControlMeta,
  evaluateCheckbox,
  evaluateDateEditor,
  evaluateInputNumber,
  evaluateSelect,
  evaluateSwitch,
  evaluateTextInput,
  findButtons,
  isControlManual,
  isIgnored,
  isScopeManual,
  readDateSnapshot,
  readSelectSnapshot,
  removeAttrIfPresent,
  setAttrIfChanged,
  toggleClassIfChanged,
} from './filter_scope_eval.js'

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

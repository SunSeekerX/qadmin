// 后台配置表单「三态高光（非默认 / 待保存 / 异常）与单行还原」共享状态引擎
// 对齐 config_highlight.scss 视觉体系, 统一判定表单字段相对默认基准值与已保存基线的偏离状态.
import { computed, inject, isReadonly, provide, ref, unref, watch } from 'vue'

const CONFIG_DIFF_KEY = Symbol('admin-config-diff')

const getByPath = (obj, path) => {
  if (!obj || typeof obj !== 'object' || !path) return undefined
  if (Object.prototype.hasOwnProperty.call(obj, path)) return obj[path]
  const parts = String(path).split('.')
  let cur = obj
  for (const part of parts) {
    if (cur === null || cur === undefined || typeof cur !== 'object') return undefined
    cur = cur[part]
  }
  return cur
}

const setByPath = (obj, path, value) => {
  if (!obj || typeof obj !== 'object' || !path || isReadonly(obj)) return false
  if (Object.prototype.hasOwnProperty.call(obj, path)) {
    obj[path] = value
    return true
  }
  const parts = String(path).split('.')
  let cur = obj
  for (let i = 0; i < parts.length - 1; i += 1) {
    const part = parts[i]
    if (!cur || typeof cur !== 'object' || isReadonly(cur)) return false
    if (cur[part] === null || cur[part] === undefined || typeof cur[part] !== 'object') {
      cur[part] = {}
    }
    cur = cur[part]
  }
  if (!cur || typeof cur !== 'object' || isReadonly(cur)) return false
  cur[parts[parts.length - 1]] = value
  return true
}

const isPlainObject = (val) => {
  if (!val || typeof val !== 'object' || Array.isArray(val) || val instanceof Date) return false
  const proto = Object.getPrototypeOf(val)
  return proto === Object.prototype || proto === null
}

const cloneConfigValue = (val) => {
  if (val === null || val === undefined || typeof val !== 'object') return val
  if (val instanceof Date) return new Date(val.getTime())
  if (Array.isArray(val)) return val.map(cloneConfigValue)
  if (isPlainObject(val)) {
    const out = {}
    for (const key of Object.keys(val)) {
      out[key] = cloneConfigValue(val[key])
    }
    return out
  }
  return val
}

export const isConfigBlank = (val) => {
  if (val === null || val === undefined) return true
  if (typeof val === 'number') return Number.isNaN(val)
  if (typeof val === 'string') return val.trim() === ''
  return false
}

/**
 * 判断两个配置值是否语义等价.
 * 约定:
 * - null / undefined / '' / NaN 视为等价的"未设置"; 0 和 false 是有效值, 不等于空.
 * - 空数组 [] 与 null/undefined 视为等价(多选框未选).
 * - 字符串数字 '60' 与数字 60 视为等价(兼容 el-input / el-input-number 混用), 但 '' 不等于 0.
 * - 对象按有效键深比较(忽略仅在一侧为 undefined/null/'' 的空字段).
 */
export const isConfigValueEqual = (a, b) => {
  if (Object.is(a, b)) return true
  if (isConfigBlank(a) && isConfigBlank(b)) return true
  if (Array.isArray(a) && a.length === 0 && (b === null || b === undefined)) return true
  if (Array.isArray(b) && b.length === 0 && (a === null || a === undefined)) return true
  if (isConfigBlank(a) || isConfigBlank(b)) return false

  if (a instanceof Date || b instanceof Date) {
    return a instanceof Date && b instanceof Date && Object.is(a.getTime(), b.getTime())
  }
  if (Array.isArray(a) || Array.isArray(b)) {
    if (!Array.isArray(a) || !Array.isArray(b) || a.length !== b.length) return false
    return a.every((item, idx) => isConfigValueEqual(item, b[idx]))
  }
  if ((typeof a === 'number' || typeof a === 'string') && (typeof b === 'number' || typeof b === 'string')) {
    return String(a).trim() === String(b).trim()
  }
  if (isPlainObject(a) && isPlainObject(b)) {
    const keys = new Set([...Object.keys(a), ...Object.keys(b)])
    for (const key of keys) {
      if (!isConfigValueEqual(a[key], b[key])) return false
    }
    return true
  }
  return false
}

const resolveSource = (source) => {
  if (typeof source === 'function') return source()
  return unref(source)
}

const collectLeafPaths = (obj, prefix = '', out = []) => {
  if (!isPlainObject(obj)) return out
  const keys = Object.keys(obj)
  if (!keys.length) {
    if (prefix) out.push(prefix)
    return out
  }
  for (const key of keys) {
    const path = prefix ? `${prefix}.${key}` : key
    const val = obj[key]
    if (isPlainObject(val)) {
      collectLeafPaths(val, path, out)
    } else {
      out.push(path)
    }
  }
  return out
}

const matchPattern = (path, pattern) => {
  if (!pattern) return false
  if (pattern.endsWith('.*')) {
    const base = pattern.slice(0, -2)
    return path === base || path.startsWith(`${base}.`)
  }
  return path === pattern || path.startsWith(`${pattern}.`)
}

const matchesAnyPattern = (path, patterns) => {
  if (!patterns || !patterns.length) return false
  for (const pattern of patterns) {
    if (matchPattern(path, pattern)) return true
  }
  return false
}

/**
 * 配置表单非默认值 / 待保存 / 异常三态 Diff 引擎.
 *
 * @param {import('vue').Ref|(() => Object)|Object} currentSource 当前表单对象
 * @param {import('vue').Ref|(() => Object)|Object} defaultSource 默认基准对象
 * @param {Object} [options]
 * @param {string[]} [options.ignore] 不参与高亮与计数的字段/前缀(如 ['id', 'name', 'description'])
 * @param {Record<string, string[]>} [options.sections] 分区到字段模式列表的映射, 用于侧栏/Tab 非默认项计数
 * @param {string[]} [options.paths] 显式指定要追踪的字段列表(省略时自动从 defaultSource 派生叶子路径)
 * @param {string[]} [options.extraPaths] 在自动派生叶子路径之外追加追踪的字段
 * @param {Record<string, (curVal: any, defVal: any, curObj: Object, defObj: Object) => boolean>} [options.isModifiedByKey] 按路径自定义偏离判定
 * @param {(path: string, curObj: Object, defObj: Object) => boolean} [options.skipWhen] 条件跳过(如子策略关闭时跳过其子项)
 * @param {import('vue').Ref<boolean>|(() => boolean)|boolean} [options.enabled] 总开关(默认 true)
 * @param {import('vue').Ref|(() => Object)|Object} [options.savedSource] 外部已保存基线快照(可选; 提供时优先用于待保存判定与还原)
 * @param {(path: string, baselineValue: any) => void} [options.revertKey] 自定义单行还原回调(兼容只读或派生 currentSource)
 */
export const useConfigDiff = (currentSource, defaultSource, options = {}) => {
  const ignorePatterns = Array.isArray(options.ignore) ? options.ignore : []
  const sections = options.sections ?? null
  const customPredicates = options.isModifiedByKey ?? null
  const skipWhen = typeof options.skipWhen === 'function' ? options.skipWhen : null
  const externalSavedSource = options.savedSource ?? null
  const customRevertKey = typeof options.revertKey === 'function' ? options.revertKey : null
  // 展示值可能来自带继承/换算的 computed。比较和还原草稿必须使用同一份可写数据。
  const editSource = options.editSource ?? currentSource
  const locked = () => Boolean(resolveSource(options.saving))

  // 交互式待保存基线(仅在用户交互前捕获或显式 markSaved 时写入, 避免异步加载数据误报待保存)
  const interactiveBaseline = ref({})
  const manualSavedSnapshot = ref(null)
  const errorMap = ref({})

  const isEnabled = () => {
    if (options.enabled === undefined) return true
    return Boolean(resolveSource(options.enabled))
  }

  const resolveSavedSnapshot = () => {
    if (externalSavedSource !== null && externalSavedSource !== undefined) {
      const snap = resolveSource(externalSavedSource)
      if (snap && typeof snap === 'object') return snap
    }
    return manualSavedSnapshot.value
  }

  // 弹窗/抽屉开关切换时自动清空交互式基线与错误态, 避免跨记录残留
  if (options.enabled !== undefined) {
    watch(
      () => isEnabled(),
      (next, prev) => {
        if (next !== prev) {
          interactiveBaseline.value = {}
          errorMap.value = {}
          if (!next) manualSavedSnapshot.value = null
        }
      },
    )
  }

  const checkSinglePath = (path, curObj, defObj) => {
    if (!path || matchesAnyPattern(path, ignorePatterns)) return false
    if (skipWhen && skipWhen(path, curObj, defObj)) return false
    const curVal = getByPath(curObj, path)
    const defVal = getByPath(defObj, path)
    if (customPredicates && typeof customPredicates[path] === 'function') {
      return Boolean(customPredicates[path](curVal, defVal, curObj, defObj))
    }
    return !isConfigValueEqual(curVal, defVal)
  }

  const trackedPaths = computed(() => {
    const defObj = resolveSource(defaultSource) ?? {}
    const base = Array.isArray(options.paths)
      ? [...options.paths]
      : collectLeafPaths(defObj)
    if (Array.isArray(options.extraPaths)) {
      for (const p of options.extraPaths) {
        if (p && !base.includes(p)) base.push(p)
      }
    }
    if (customPredicates) {
      for (const p of Object.keys(customPredicates)) {
        if (p && !base.includes(p)) base.push(p)
      }
    }
    return base.filter((p) => !matchesAnyPattern(p, ignorePatterns))
  })

  const modifiedKeys = computed(() => {
    const result = new Set()
    if (!isEnabled()) return result
    const curObj = resolveSource(currentSource) ?? {}
    const defObj = resolveSource(defaultSource) ?? {}
    for (const path of trackedPaths.value) {
      if (checkSinglePath(path, curObj, defObj)) {
        result.add(path)
      }
    }
    return result
  })

  const totalCount = computed(() => modifiedKeys.value.size)

  const sectionCounts = computed(() => {
    const counts = {}
    if (!sections) return counts
    const mod = modifiedKeys.value
    for (const [sectionKey, patterns] of Object.entries(sections)) {
      let n = 0
      for (const path of mod) {
        if (matchesAnyPattern(path, patterns)) n += 1
      }
      counts[sectionKey] = n
    }
    return counts
  })

  const captureBaselineIfNeeded = (path) => {
    if (!isEnabled() || !path || locked()) return
    if (resolveSavedSnapshot()) return
    const key = String(path).trim()
    if (!key || matchesAnyPattern(key, ignorePatterns)) return
    if (Object.prototype.hasOwnProperty.call(interactiveBaseline.value, key)) return
    const curObj = resolveSource(editSource) ?? {}
    interactiveBaseline.value = {
      ...interactiveBaseline.value,
      [key]: cloneConfigValue(getByPath(curObj, key)),
    }
  }

  const markSaved = (snapshotObj) => {
    interactiveBaseline.value = {}
    errorMap.value = {}
    if (snapshotObj !== undefined) {
      manualSavedSnapshot.value = snapshotObj ? cloneConfigValue(snapshotObj) : null
    } else if (!externalSavedSource) {
      const curObj = resolveSource(editSource)
      if (curObj && typeof curObj === 'object') {
        manualSavedSnapshot.value = cloneConfigValue(curObj)
      }
    }
  }

  const resetBaseline = () => {
    interactiveBaseline.value = {}
    manualSavedSnapshot.value = null
    errorMap.value = {}
  }

  const pendingKeys = computed(() => {
    const result = new Set()
    if (!isEnabled()) return result
    const curObj = resolveSource(editSource) ?? {}
    const savedSnap = resolveSavedSnapshot()
    if (savedSnap) {
      const candidates = new Set([...trackedPaths.value, ...collectLeafPaths(savedSnap)])
      for (const path of candidates) {
        if (!path || matchesAnyPattern(path, ignorePatterns)) continue
        if (skipWhen && skipWhen(path, curObj, savedSnap)) continue
        if (!isConfigValueEqual(getByPath(curObj, path), getByPath(savedSnap, path))) {
          result.add(path)
        }
      }
      return result
    }
    const baseMap = interactiveBaseline.value
    for (const key of Object.keys(baseMap)) {
      if (matchesAnyPattern(key, ignorePatterns)) continue
      const defObj = resolveSource(defaultSource) ?? {}
      if (skipWhen && skipWhen(key, curObj, defObj)) continue
      if (!isConfigValueEqual(getByPath(curObj, key), baseMap[key])) {
        result.add(key)
      }
    }
    return result
  })

  const pendingCount = computed(() => pendingKeys.value.size)

  const isPending = (path) => {
    if (!isEnabled() || !path) return false
    const key = String(path).trim()
    if (!key || matchesAnyPattern(key, ignorePatterns)) return false
    const pend = pendingKeys.value
    if (pend.has(key)) return true
    if (key.endsWith('.*')) {
      for (const item of pend) {
        if (matchPattern(item, key)) return true
      }
      return false
    }
    const savedSnap = resolveSavedSnapshot()
    if (savedSnap) {
      const curObj = resolveSource(editSource) ?? {}
      if (isPlainObject(getByPath(savedSnap, key))) {
        for (const item of pend) {
          if (item.startsWith(`${key}.`)) return true
        }
        return false
      }
      return !isConfigValueEqual(getByPath(curObj, key), getByPath(savedSnap, key))
    }
    for (const item of pend) {
      if (item.startsWith(`${key}.`)) return true
    }
    return false
  }

  const failPending = (message) => {
    const errors = {}
    for (const key of pendingKeys.value) errors[key] = String(message || '保存失败')
    errorMap.value = errors
  }

  const errorKeys = computed(() => new Set(Object.keys(errorMap.value)))

  const setError = (path, message = '校验失败') => {
    const key = String(path ?? '').trim()
    if (!key) return
    errorMap.value = { ...errorMap.value, [key]: String(message || '校验失败') }
  }

  const clearErrors = (path) => {
    if (!path) {
      errorMap.value = {}
      return
    }
    const key = String(path).trim()
    if (Object.prototype.hasOwnProperty.call(errorMap.value, key)) {
      const next = { ...errorMap.value }
      delete next[key]
      errorMap.value = next
    }
  }

  const isError = (path) => {
    if (!isEnabled() || !path) return false
    const key = String(path).trim()
    if (!key) return false
    if (Object.prototype.hasOwnProperty.call(errorMap.value, key)) return true
    for (const errKey of Object.keys(errorMap.value)) {
      if (matchPattern(errKey, key)) return true
    }
    return false
  }

  const errorOf = (path) => {
    const key = String(path ?? '').trim()
    return errorMap.value[key] ?? ''
  }

  const canRevert = (path) => {
    if (!path) return false
    if (customRevertKey) return true
    if (isReadonly(editSource)) return false
    const target = resolveSource(editSource)
    return Boolean(target && typeof target === 'object' && !isReadonly(target) && target === resolveSource(editSource))
  }

  const baselineOf = (path) => {
    const key = String(path ?? '').trim()
    if (!key) return undefined
    const savedSnap = resolveSavedSnapshot()
    if (savedSnap) return getByPath(savedSnap, key)
    if (Object.prototype.hasOwnProperty.call(interactiveBaseline.value, key)) {
      return interactiveBaseline.value[key]
    }
    return undefined
  }

  const revertKey = (path) => {
    const key = String(path ?? '').trim()
    if (!key || !isEnabled() || locked()) return false
    const savedSnap = resolveSavedSnapshot()
    const hasInteractive = Object.prototype.hasOwnProperty.call(interactiveBaseline.value, key)
    if (!savedSnap && !hasInteractive) return false
    const baseVal = cloneConfigValue(savedSnap ? getByPath(savedSnap, key) : interactiveBaseline.value[key])
    if (customRevertKey) {
      if (customRevertKey(key, baseVal) === false) return false
      clearErrors(key)
      return true
    }
    if (!canRevert(key)) return false
    const curObj = resolveSource(editSource)
    const ok = setByPath(curObj, key, baseVal)
    if (ok) {
      options.onRevert?.(key)
      clearErrors(key)
    }
    return ok
  }

  const revertAll = () => {
    if (locked()) return
    const keys = [...pendingKeys.value]
    for (const key of keys) {
      revertKey(key)
    }
    clearErrors()
  }

  const isModified = (path) => {
    if (!isEnabled() || !path) return false
    const key = String(path).trim()
    if (!key || matchesAnyPattern(key, ignorePatterns)) return false
    const mod = modifiedKeys.value
    if (mod.has(key)) return true
    if (key.endsWith('.*')) {
      for (const item of mod) {
        if (matchPattern(item, key)) return true
      }
      return false
    }
    const curObj = resolveSource(currentSource) ?? {}
    const defObj = resolveSource(defaultSource) ?? {}
    if (isPlainObject(getByPath(defObj, key))) {
      for (const item of mod) {
        if (item.startsWith(`${key}.`)) return true
      }
      return false
    }
    return checkSinglePath(key, curObj, defObj)
  }

  const cls = (path) => {
    if (isError(path)) return 'is-config-error'
    if (isPending(path)) return 'is-config-pending'
    return isModified(path) ? 'is-config-non-default' : ''
  }

  const count = (patterns) => {
    if (!Array.isArray(patterns) || !patterns.length) return 0
    let n = 0
    for (const path of modifiedKeys.value) {
      if (matchesAnyPattern(path, patterns)) n += 1
    }
    return n
  }

  const sectionCount = (sectionKey) => sectionCounts.value[sectionKey] ?? 0

  const defaultOf = (path) => getByPath(resolveSource(defaultSource) ?? {}, path)

  return {
    modifiedKeys,
    pendingKeys,
    pendingCount,
    errorKeys,
    totalCount,
    sectionCounts,
    isModified,
    isPending,
    isError,
    errorOf,
    setError,
    clearErrors,
    captureBaselineIfNeeded,
    locked,
    failPending,
    markSaved,
    resetBaseline,
    canRevert,
    baselineOf,
    revertKey,
    revertAll,
    cls,
    count,
    sectionCount,
    defaultOf,
  }
}

export const provideConfigDiff = (diff) => {
  provide(CONFIG_DIFF_KEY, diff)
  return diff
}

export const useInjectedConfigDiff = () => inject(CONFIG_DIFF_KEY, null)

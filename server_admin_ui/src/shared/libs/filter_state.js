// 双端(admin/client)共用筛选高亮状态引擎: 空值/默认值判定、前缀规范化、手动搜索"已改未搜"待应用态与 Chips 派生.
import { computed, ref, unref } from 'vue'

export const isFilterValueEmpty = (value) => {
  if (value === null || value === undefined || value === false) return true
  if (typeof value === 'number') return Number.isNaN(value)
  if (typeof value === 'string') return value.trim() === ''
  if (Array.isArray(value)) return value.length === 0 || value.every(isFilterValueEmpty)
  return false
}

const valuesEqual = (a, b, isEmpty) => {
  if (isEmpty(a) && isEmpty(b)) return true
  if (a instanceof Date || b instanceof Date) {
    return a instanceof Date && b instanceof Date && Object.is(a.getTime(), b.getTime())
  }
  if (Array.isArray(a) || Array.isArray(b)) {
    if (!Array.isArray(a) || !Array.isArray(b) || a.length !== b.length) return false
    return a.every((item, idx) => valuesEqual(item, b[idx], isEmpty))
  }
  if ((typeof a === 'string' || typeof a === 'number') && (typeof b === 'string' || typeof b === 'number')) {
    return String(a).trim() === String(b).trim()
  }
  return Object.is(a, b)
}

export const isFilterValueEqual = (a, b) => valuesEqual(a, b, isFilterValueEmpty)

export const cloneFilterValue = (value) => {
  if (typeof value === 'function') return cloneFilterValue(value())
  if (value instanceof Date) return new Date(value.getTime())
  if (Array.isArray(value)) return value.map(cloneFilterValue)
  if (value && typeof value === 'object') return { ...value }
  return value
}

/**
 * 判定筛选字段是否偏离默认值而处于生效态.
 * 注意: 0 / '0' 属于合法有效值(如未分组=0、禁用=0), 不会被误判为空.
 */
export const isFilterFieldActive = (value, defaultValue = '', { emptyEqualsDefault = false } = {}) => {
  const def = typeof defaultValue === 'function' ? defaultValue() : defaultValue
  if (isFilterValueEmpty(def)) return !isFilterValueEmpty(value)
  if (emptyEqualsDefault && isFilterValueEmpty(value)) return false
  return !isFilterValueEqual(value, def)
}

// 规范化无外置标签控件的短前缀(如 "全部出站档" -> "出站档", "锁定/封禁" -> "锁定/封禁", 过长提示语跳过).
export const normalizeFilterPrefix = (raw) => {
  if (!raw || typeof raw !== 'string') return ''
  let text = raw
    .trim()
    .replace(/[（(][^）)]*[）)]/g, '')
    .replace(/^(?:全部|所有|请选择|选择|搜索\s*\/\s*选择|搜索\s*\/|搜索|筛选|按)/, '')
    .replace(/^(?:All\s+|Select\s+|Filter\s+by\s+|Все\s+|Выберите\s+)/i, '')
    .replace(/[:：]\s*(?:全部|所有|不限|不指定)$/, '')
    .replace(/(?:筛选|选择|过滤)$/, '')
    .replace(/[:：]+$/, '')
    .trim()
  if (!text) return ''
  // 多维度搜索提示(如 "名称/邮箱/ID/...")不适合做短前缀
  if ((text.match(/\//g)?.length ?? 0) >= 2) return ''
  const visualLen = estimateCharUnits(text)
  if (visualLen > 7.5) return ''
  return text
}

const estimateCharUnits = (text) => {
  let units = 0
  for (const ch of String(text)) {
    units += ch.charCodeAt(0) <= 0x7f ? 0.62 : 1.0
  }
  return units
}

// 估算前缀("状态:")占用宽度(单位 em), 用于配合 --admin-field-w 动态补宽防止截断选项文本.
export const estimatePrefixBumpEm = (prefix) => {
  if (!prefix) return 0
  const units = estimateCharUnits(prefix)
  return Number((units + 1.15).toFixed(2))
}

export const toCssQuoted = (text) => JSON.stringify(String(text))

export const isSelectValueEmpty = (value) => {
  if (value === null || value === undefined) return true
  if (typeof value === 'number') return Number.isNaN(value)
  if (typeof value === 'string') return value.trim() === ''
  if (Array.isArray(value)) return value.length === 0 || value.every(isSelectValueEmpty)
  return false
}

export const isSelectValueEqual = (a, b) => valuesEqual(a, b, isSelectValueEmpty)

const DEFAULT_ALL_LABEL_RE =
  /^(?:全部|所有|不限|不指定|All(?:\s|$)|Все(?:\s|$))|[:：]\s*(?:全部|所有|不限|不指定)(?:$|[\u4e00-\u9fa5]{1,4}$)/i

export const isDefaultAllLabel = (label) => DEFAULT_ALL_LABEL_RE.test(String(label ?? '').trim())

/**
 * 结合选项真实值与文案判定下拉框是否处于"无筛选/默认全量"状态:
 * - 优先核对显式默认值(支持值或文案匹配)与真实选项值, 避免合法业务名称以"全部"开头(如"全部测试账号", value="named")被误判为未筛选
 * - 空值(null/undefined/""/[])、"all"/"*" 哨兵值直接判无筛选; 0 / -1 仅在文案明确为全量标签时判无筛选(保留 "未分组=0"、"禁用=0" 生效态)
 */
export const isSelectValueUnfiltered = (value, label = '', defaultValue = undefined) => {
  const labelText = String(label ?? '').trim()
  if (defaultValue !== undefined && defaultValue !== null) {
    if (isSelectValueEqual(value, defaultValue)) return true
    if (labelText && labelText === String(defaultValue).trim()) return true
    return false
  }
  if (isSelectValueEmpty(value)) return true
  if (typeof value === 'string' && /^(?:all|\*)$/i.test(value.trim())) return true
  if ((value === 0 || value === -1) && isDefaultAllLabel(labelText)) return true
  return false
}

const defaultFormatValue = (value) => {
  if (Array.isArray(value)) return value.filter((item) => !isFilterValueEmpty(item)).join(' ~ ')
  if (typeof value === 'boolean') return value ? '是' : '否'
  return String(value ?? '').trim()
}

/**
 * 统一筛选高亮状态 composable:
 * - 自动按默认值判定 active / idle
 * - 对 manual:true 字段维护已提交快照, 区分 pending("已改未搜") 与 active("已生效")
 * - 同步派生 activeItems (Chips)、activeCount、groupCount、pendingCount 与 fieldBind
 */
export const useActiveFilters = (fieldsOrGetter, options = {}) => {
  const fields = computed(() => {
    const list = typeof fieldsOrGetter === 'function' ? fieldsOrGetter() : unref(fieldsOrGetter)
    return Array.isArray(list) ? list.filter(Boolean) : []
  })

  const fieldMap = computed(() => {
    const map = new Map()
    for (const field of fields.value) map.set(field.key, field)
    return map
  })

  // 已应用快照(仅针对 manual:true 字段; 初始值视为已应用, 避免首屏默认/URL回显误判待应用)
  const applied = ref({})
  const ensureSnapshot = () => {
    let changed = false
    const next = { ...applied.value }
    for (const field of fields.value) {
      if (field.manual && !field.getApplied && !Object.prototype.hasOwnProperty.call(next, field.key)) {
        next[field.key] = cloneFilterValue(field.get())
        changed = true
      }
    }
    if (changed) applied.value = next
  }
  ensureSnapshot()

  const commitApplied = (keys) => {
    const next = { ...applied.value }
    const keySet = Array.isArray(keys) ? new Set(keys) : keys ? new Set([keys]) : null
    for (const field of fields.value) {
      if (!field.manual || field.getApplied) continue
      if (keySet && !keySet.has(field.key)) continue
      next[field.key] = cloneFilterValue(field.get())
    }
    applied.value = next
  }

  const resetApplied = () => {
    const next = {}
    for (const field of fields.value) {
      if (!field.manual || field.getApplied) continue
      next[field.key] = cloneFilterValue(field.defaultValue ?? '')
    }
    applied.value = next
  }

  const getAppliedValue = (field) => {
    if (!field.manual) return field.get()
    if (field.getApplied) return field.getApplied()
    if (Object.prototype.hasOwnProperty.call(applied.value, field.key)) return applied.value[field.key]
    return field.get()
  }

  const checkActive = (field, value) => {
    if (typeof field.isActive === 'function') return Boolean(field.isActive(value))
    return isFilterFieldActive(value, field.defaultValue ?? '', {
      emptyEqualsDefault: Boolean(field.emptyEqualsDefault),
    })
  }

  const getFieldState = (field) => {
    if (!field) return 'idle'
    const current = field.get()
    if (field.manual) {
      const snap = getAppliedValue(field)
      if (!isFilterValueEqual(current, snap)) return 'pending'
    }
    return checkActive(field, current) ? 'active' : 'idle'
  }

  const fieldState = (key) => getFieldState(fieldMap.value.get(key))

  const isActive = (key) => fieldState(key) === 'active'
  const isPending = (key) => fieldState(key) === 'pending'

  const fieldClass = (key) => {
    const state = fieldState(key)
    if (state === 'pending') return 'is-filter-pending'
    if (state === 'active') return 'is-filter-active'
    return ''
  }

  const resolvePrefix = (field) => {
    if (!field) return ''
    if (field.prefix === false) return ''
    if (typeof field.prefix === 'string') return field.prefix.trim()
    if (field.prefix === true || (options.autoPrefix && !field.manual && field.prefix !== false)) {
      return field.label || ''
    }
    return ''
  }

  const fieldBind = (key) => {
    const field = fieldMap.value.get(key)
    const state = getFieldState(field)
    const prefix = state !== 'idle' ? resolvePrefix(field) : ''
    const bind = {
      class: state === 'pending' ? 'is-filter-pending' : state === 'active' ? 'is-filter-active' : '',
      'data-filter-state': state,
    }
    if (prefix) {
      bind['data-filter-prefix'] = prefix
      bind.style = {
        '--filter-prefix-label': toCssQuoted(`${prefix}:`),
        '--filter-prefix-bump': `${estimatePrefixBumpEm(prefix)}em`,
      }
    }
    return bind
  }

  const clearField = (key) => {
    const field = fieldMap.value.get(key)
    if (!field) return
    if (typeof field.onClear === 'function') {
      field.onClear()
    } else if (typeof field.set === 'function') {
      field.set(cloneFilterValue(field.defaultValue ?? ''))
    }
    if (field.manual) commitApplied(key)
    if (typeof options.onRemove === 'function') options.onRemove(key)
    else if (typeof options.onChange === 'function') options.onChange(key)
  }

  const clearAll = () => {
    if (typeof options.onReset === 'function') {
      options.onReset()
      commitApplied()
      return
    }
    for (const field of fields.value) {
      if (typeof field.onClear === 'function') field.onClear()
      else if (typeof field.set === 'function') field.set(cloneFilterValue(field.defaultValue ?? ''))
    }
    commitApplied()
    if (typeof options.onChange === 'function') options.onChange()
  }

  // Chips 列表: 仅展示已生效筛选(避免输入关键词过程中每打一个字就弹出新行造成表格跳动);
  // 若已生效的手动字段正在被修改, 对应 Chip 标记 pending 提示"待应用".
  const activeItems = computed(() => {
    const items = []
    for (const field of fields.value) {
      if (field.hideChip) continue
      const current = field.get()
      const appliedVal = getAppliedValue(field)
      const appliedActive = checkActive(field, appliedVal)
      if (!appliedActive) continue
      const pending = Boolean(field.manual && !isFilterValueEqual(current, appliedVal))
      const valueText =
        typeof field.format === 'function' ? field.format(appliedVal) : defaultFormatValue(appliedVal)
      if (!valueText) continue
      items.push({
        key: field.key,
        label: field.label || field.key,
        valueText,
        group: field.group || 'main',
        pending,
        removable: field.removable !== false,
        remove: () => clearField(field.key),
      })
    }
    return items
  })

  // 生效总数(含 hideChip 但已生效字段; 对手动字段以"当前或已应用"任一生效统计, 保证清除按钮在用户输入后即可点击)
  const activeCount = computed(() => {
    let count = 0
    for (const field of fields.value) {
      if (field.excludeFromCount) continue
      const current = field.get()
      const appliedVal = getAppliedValue(field)
      if (checkActive(field, current) || checkActive(field, appliedVal)) count += 1
    }
    return count
  })

  const appliedCount = computed(() => {
    let count = 0
    for (const field of fields.value) {
      if (field.excludeFromCount) continue
      if (checkActive(field, getAppliedValue(field))) count += 1
    }
    return count
  })

  const pendingCount = computed(() => {
    let count = 0
    for (const field of fields.value) {
      if (field.manual && !isFilterValueEqual(field.get(), getAppliedValue(field))) count += 1
    }
    return count
  })

  const groupCount = (groupName) => {
    let count = 0
    for (const field of fields.value) {
      if (field.excludeFromCount || (field.group || 'main') !== groupName) continue
      const current = field.get()
      const appliedVal = getAppliedValue(field)
      if (checkActive(field, current) || checkActive(field, appliedVal)) count += 1
    }
    return count
  }

  return {
    fields,
    applied,
    commitApplied,
    resetApplied,
    fieldState,
    isActive,
    isPending,
    fieldClass,
    fieldBind,
    activeItems,
    activeCount,
    appliedCount,
    pendingCount,
    groupCount,
    clearField,
    clearAll,
  }
}

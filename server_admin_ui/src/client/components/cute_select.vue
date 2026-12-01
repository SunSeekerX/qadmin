<template>
  <div class="cute-select" :class="[sizeClass, { disabled, 'is-filter-active': isFilterActive }]" ref="containerRef">
    <button type="button" class="cute-select-trigger" :disabled="disabled" :aria-label="label" @click="toggle">
      <span v-if="isFilterActive && filterPrefix" class="cute-select-prefix">{{ filterPrefix }}:</span>
      <!-- 选中项可选 icon/color 标记(如协议下拉):有 icon 出图标, 否则有 color 出色点; 面板 Teleport 到 body 用行内色值不依赖主题类 -->
      <span v-if="selectedOption?.chipBg" class="cute-select-chip" :style="{ background: selectedOption.chipBg }">
        <Icon
          v-if="selectedOption.icon"
          :icon="selectedOption.icon"
          class="cute-select-marker-icon"
          :style="{ color: selectedOption.color || '#fff' }"
        />
        <span class="cute-select-chip-label">{{ selectedLabel || placeholder }}</span>
      </span>
      <Icon
        v-else-if="selectedOption?.icon"
        :icon="selectedOption.icon"
        class="cute-select-marker-icon"
        :style="selectedOption.color ? { color: selectedOption.color } : undefined"
      />
      <span
        v-else-if="selectedOption?.color"
        class="cute-select-marker-dot"
        :style="{ background: selectedOption.color }"
      ></span>
      <span v-if="!selectedOption?.chipBg" class="cute-select-label" :class="{ 'is-placeholder': !selectedLabel }">
        {{ selectedLabel || placeholder }}
      </span>
      <Icon icon="lucide:chevron-down" class="cute-select-arrow" :class="{ open: isOpen }" />
    </button>
    <Teleport to="body">
      <Transition name="cute-dropdown">
        <div
          v-if="isOpen"
          class="cute-select-panel"
          :class="[sizeClass, panelClass, { 'panel-up': dropUp }]"
          :style="panelStyle"
          ref="panelRef"
        >
          <input
            v-if="showSearch"
            ref="searchRef"
            v-model="searchText"
            class="cute-select-search"
            :placeholder="t('t_select_search_ph')"
            @keydown.enter="onSearchEnter"
            @compositionstart="composing = true"
            @compositionend="composing = false"
          />
          <div class="cute-select-options">
            <button v-if="createOption" type="button" class="cute-select-option" @click="select(createOption)">
              <span class="cute-select-dot"></span>
              <span>{{ createOption.label }}</span>
            </button>
            <template v-for="row in renderRows" :key="row.key">
              <div v-if="row.type === 'group'" class="cute-select-group">{{ row.label }}</div>
              <!-- 逐项禁用: option.disabled=true 的项置灰不可点(调用方用于"可见但不可选",如协议面不匹配的分组) -->
              <button
                v-else
                type="button"
                :disabled="!!row.opt.disabled"
                class="cute-select-option"
                :class="{ active: isSelected(row.opt.value), 'is-disabled': !!row.opt.disabled }"
                @click="select(row.opt)"
              >
                <span class="cute-select-dot" :class="{ visible: isSelected(row.opt.value) }"></span>
                <span v-if="row.opt.chipBg" class="cute-select-chip" :style="{ background: row.opt.chipBg }">
                  <Icon
                    v-if="row.opt.icon"
                    :icon="row.opt.icon"
                    class="cute-select-marker-icon"
                    :style="{ color: row.opt.color || '#fff' }"
                  />
                  <span class="cute-select-chip-label">{{ row.opt.label }}</span>
                </span>
                <template v-else>
                  <Icon
                    v-if="row.opt.icon"
                    :icon="row.opt.icon"
                    class="cute-select-marker-icon"
                    :style="row.opt.color ? { color: row.opt.color } : undefined"
                  />
                  <span
                    v-else-if="row.opt.color"
                    class="cute-select-marker-dot"
                    :style="{ background: row.opt.color }"
                  ></span>
                  <span>{{ row.opt.label }}</span>
                </template>
              </button>
            </template>
            <div v-if="!hasOptionRows && !createOption" class="cute-select-more">
              {{ emptyText || t('t_select_empty') }}
            </div>
            <div v-if="hiddenCount > 0" class="cute-select-more">
              {{ t('t_select_more_options', { n: hiddenCount }) }}
            </div>
          </div>
        </div>
      </Transition>
    </Teleport>
  </div>
</template>

<script setup>
import { ref, computed, watch, nextTick, onMounted, onUnmounted } from 'vue'
import { useI18n } from 'vue-i18n'
import { Icon } from '@iconify/vue'

import { isFilterFieldActive } from '@/shared/libs/filter_state.js'
import { useDisplaySettings } from '@/client/theme/display.js'

const props = defineProps({
  modelValue: { default: null },
  label: { type: String, default: undefined },
  panelClass: { type: String, default: '' },
  options: { type: Array, required: true },
  placeholder: { type: String, default: '' },
  disabled: { type: Boolean, default: false },
  size: { type: String, default: 'md' },
  // 大列表(如上千个 key)开启: 面板内搜索过滤, 渲染上限防 DOM 爆炸
  searchable: { type: Boolean, default: false },
  // allow-create: 面板内输入框可键入清单外的自定义值(渠道未声明模型/自定义时长等), 回车或点顶部创建项确认
  allowCreate: { type: Boolean, default: false },
  // options 为空时面板内的空态文案,调用方可解释"为什么没有选项";缺省用通用文案
  emptyText: { type: String, default: '' },
  // multiple: 多选模式, modelValue 为数组; 点选 toggle 加入/移除且不收起面板, 触发器显示已选 label 逗号拼接
  multiple: { type: Boolean, default: false },
  // 筛选高亮 opt-in: 传入 filterActive 或 filterDefault 时生效态自动高亮, 不影响编辑表单下拉
  filterActive: { type: Boolean, default: undefined },
  filterDefault: { default: undefined },
  filterPrefix: { type: String, default: '' },
  emptyEqualsDefault: { type: Boolean, default: false },
})

const { t } = useI18n()
const { displayRevision } = useDisplaySettings()

const isFilterActive = computed(() => {
  if (props.filterActive !== undefined) return props.filterActive
  if (props.filterDefault !== undefined) {
    return isFilterFieldActive(props.modelValue, props.filterDefault, {
      emptyEqualsDefault: props.emptyEqualsDefault,
    })
  }
  return false
})

// search: searchable 下用户键入时按防抖 emit 搜索词(含清空时的空串), 供调用方做服务端筛选.
// DEC_20260726_161233 本地过滤只能过滤"已经拉下来的那批": 精简下拉类接口后端都有条数硬上限
// (如企业成员 options 上限 1000), 超上限的后半截人在本地怎么搜都搜不出来.监听方按此词重拉即可;
// 不监听的调用方行为完全不变(纯加法, 零回归)
const emit = defineEmits(['update:modelValue', 'change', 'search'])

const isOpen = ref(false)
const dropUp = ref(false)
const containerRef = ref(null)
const panelRef = ref(null)
const panelStyle = ref({})

const sizeClass = computed(() => `size-${props.size}`)

// options 支持两种形态: 扁平项数组, 或含分组项 { group: '标题', options: [...] } 与扁平项混排
// normalizedGroups: 归一成 [{ group, options: [{value,label}] }], 无分组则单个 group='' 桶
const normalizedGroups = computed(() => {
  const groups = []
  let flatBucket = null
  // 保留整对象(透传可选 icon/color 字段);原始值(字符串/数字)包成 {value,label}
  const toOption = (o) => (typeof o === 'object' && o !== null ? o : { value: o, label: String(o) })
  for (const item of props.options) {
    if (item && typeof item === 'object' && Array.isArray(item.options)) {
      groups.push({ group: item.group ?? '', options: item.options.map(toOption) })
    } else {
      if (!flatBucket) {
        flatBucket = { group: '', options: [] }
        groups.push(flatBucket)
      }
      flatBucket.options.push(toOption(item))
    }
  }
  return groups
})

// 全量扁平选项(选中 label 查找 / 空态判定用, 不受搜索截断影响)
const normalizedOptions = computed(() => normalizedGroups.value.flatMap((g) => g.options))
// 已见过的选项缓存: 远程搜索类下拉会把 options 换成"当前这批结果".若操作者选中了第 1000 名之后的人,
// 面板关闭时 search 会 emit 空串把 options 还原成默认前 1000 项, 触发器若只认当前 options, 已选值就会瞬间变空白,
// 看起来像"没选上"但实际筛选还在生效.这里按组件实例缓存见过的 value->option, 当前批次缺席时回退到缓存里的 label/icon/color
const seenOptionMap = ref(new Map())
watch(
  normalizedOptions,
  (opts) => {
    for (const opt of opts) seenOptionMap.value.set(opt.value, opt)
  },
  { immediate: true },
)

const showSearch = computed(() => props.searchable || props.allowCreate)

const selectedLabel = computed(() => {
  // multiple: 已选值数组 -> 各自 label 逗号拼接(触发器 nowrap + 父级宽度约束出省略号)
  if (props.multiple) {
    const vals = Array.isArray(props.modelValue) ? props.modelValue : []
    if (!vals.length) return ''
    return vals
      .map(
        (v) => (normalizedOptions.value.find((o) => o.value === v) ?? seenOptionMap.value.get(v))?.label ?? String(v),
      )
      .join(', ')
  }
  const found =
    normalizedOptions.value.find((o) => o.value === props.modelValue) ?? seenOptionMap.value.get(props.modelValue)
  if (found) return found.label
  // allow-create: 选中值不在 options(用户手输)时直接回显该值
  if (props.allowCreate && props.modelValue != null && props.modelValue !== '') return String(props.modelValue)
  return ''
})

// 单选选中项对象(触发器渲染 icon/color 用);multiple 或未命中返 null
const selectedOption = computed(() =>
  props.multiple
    ? null
    : (normalizedOptions.value.find((o) => o.value === props.modelValue) ??
      seenOptionMap.value.get(props.modelValue) ??
      null),
)

const isSelected = (val) =>
  props.multiple ? Array.isArray(props.modelValue) && props.modelValue.includes(val) : val === props.modelValue

// searchable: 按 label 过滤 + 最多渲染 100 条(选中值 label 查找走全量 normalizedOptions, 不受截断影响)
const searchText = ref('')
const composing = ref(false)
const searchRef = ref(null)
const SEARCH_RENDER_CAP = 100

// 服务端筛选钩子: 键入 300ms 后 emit 一次(打字过程不打接口), 面板关闭时清空搜索词也会 emit 空串让调用方还原默认列表
let searchEmitTimer = null
watch(searchText, (q) => {
  if (searchEmitTimer) clearTimeout(searchEmitTimer)
  searchEmitTimer = setTimeout(() => emit('search', q.trim()), 300)
})
onUnmounted(() => {
  if (searchEmitTimer) clearTimeout(searchEmitTimer)
})

// 分组内按 label 过滤, 空分组丢弃; searchable 关闭时保留全部
const filteredGroups = computed(() => {
  if (!showSearch.value) return normalizedGroups.value
  const q = searchText.value.trim().toLowerCase()
  if (!q) return normalizedGroups.value
  return normalizedGroups.value
    .map((g) => ({ group: g.group, options: g.options.filter((o) => String(o.label).toLowerCase().includes(q)) }))
    .filter((g) => g.options.length)
})

// 匹配到的选项总数(截断提示用)
const filteredCount = computed(() => filteredGroups.value.reduce((n, g) => n + g.options.length, 0))

// 展开成渲染行: 分组标题行(group 非空时) + 选项行, 选项累计到 SEARCH_RENDER_CAP 截断
const renderRows = computed(() => {
  const cap = showSearch.value ? SEARCH_RENDER_CAP : Infinity
  const rows = []
  let count = 0
  for (const g of filteredGroups.value) {
    if (count >= cap) break
    const groupRows = []
    for (const opt of g.options) {
      if (count >= cap) break
      groupRows.push({ type: 'option', key: 'o:' + String(opt.value), opt })
      count++
    }
    if (!groupRows.length) continue
    if (g.group) rows.push({ type: 'group', key: 'g:' + g.group, label: g.group })
    rows.push(...groupRows)
  }
  return rows
})
const hasOptionRows = computed(() => renderRows.value.some((r) => r.type === 'option'))
const hiddenCount = computed(() => (showSearch.value ? Math.max(0, filteredCount.value - SEARCH_RENDER_CAP) : 0))

// allow-create: 输入值不匹配任何现有选项时, 顶部给一个"用此值"的创建项
const createOption = computed(() => {
  if (!props.allowCreate) return null
  const q = searchText.value.trim()
  if (!q) return null
  const exists = normalizedOptions.value.some((o) => String(o.label) === q || String(o.value) === q)
  return exists ? null : { value: q, label: q }
})
const onSearchEnter = (event) => {
  if (composing.value || event.isComposing || event.keyCode === 229) return
  event.preventDefault()
  if (createOption.value) {
    select(createOption.value)
    return
  }
  if (!props.allowCreate) return
  const firstOpt = renderRows.value.find((r) => r.type === 'option')
  if (firstOpt) select(firstOpt.opt)
}

watch(isOpen, (open) => {
  if (open && showSearch.value)
    nextTick(() => {
      if (isOpen.value) searchRef.value?.focus()
    })
  if (!open) searchText.value = ''
})
watch(
  () => props.disabled,
  (disabled) => {
    if (disabled) isOpen.value = false
  },
)

// Teleport 到 body 后面板脱离主题变量作用域,需要从触发器祖先读取 CSS 变量注入面板
const themeVarKeys = [
  '--glass-bg',
  '--glass-bg-dialog',
  '--glass-blur',
  '--glass-border',
  '--btn-bg-hover',
  '--btn-bg-active',
  '--btn-active-color',
  '--text-primary',
  '--text-secondary',
  '--text-muted',
  '--accent',
]

const updatePanelPosition = () => {
  const rect = containerRef.value?.getBoundingClientRect()
  if (!rect) return
  const spaceBelow = Math.max(0, window.innerHeight - rect.bottom - 14)
  const spaceAbove = Math.max(0, rect.top - 14)
  const up = spaceBelow < 220 && spaceAbove > spaceBelow
  dropUp.value = up

  // 从触发器所在 DOM 读取主题变量,注入到面板 inline style
  const cs = getComputedStyle(containerRef.value)
  const vars = {}
  for (const k of themeVarKeys) {
    const v = cs.getPropertyValue(k).trim()
    if (v) vars[k] = v
  }

  const minWidth = Math.min(rect.width, Math.max(0, window.innerWidth - 16))
  const left = Math.min(Math.max(8, rect.left), window.innerWidth - minWidth - 8)
  panelStyle.value = {
    position: 'fixed',
    left: `${left}px`,
    minWidth: `${minWidth}px`,
    maxWidth: `${Math.max(0, window.innerWidth - left - 8)}px`,
    maxHeight: `${up ? spaceAbove : spaceBelow}px`,
    overflow: 'auto',
    ...(up
      ? { bottom: `${window.innerHeight - rect.top + 6}px`, top: 'auto' }
      : { top: `${rect.bottom + 6}px`, bottom: 'auto' }),
    ...vars,
  }
}

watch(
  displayRevision,
  () => {
    if (isOpen.value) nextTick(updatePanelPosition)
  },
  { flush: 'post' },
)

const toggle = () => {
  if (props.disabled) return
  if (isOpen.value) {
    isOpen.value = false
  } else {
    updatePanelPosition()
    isOpen.value = true
  }
}

const select = (opt) => {
  // 逐项禁用守卫: 除模板的 :disabled 外这里再挡一次(键盘/程序化调用不经按钮的 disabled)
  if (props.disabled || opt?.disabled) return
  // multiple: toggle 加入/移除, 面板不收起(方便连续多选)
  if (props.multiple) {
    const vals = Array.isArray(props.modelValue) ? props.modelValue : []
    const next = vals.includes(opt.value) ? vals.filter((v) => v !== opt.value) : [...vals, opt.value]
    emit('update:modelValue', next)
    emit('change', next)
    return
  }
  if (opt.value === props.modelValue) {
    isOpen.value = false
    return
  }
  emit('update:modelValue', opt.value)
  emit('change', opt.value)
  // 微延迟收起,让用户看到选中反馈
  setTimeout(() => {
    isOpen.value = false
  }, 80)
}

const handleClickOutside = (e) => {
  if (!containerRef.value?.contains(e.target) && !panelRef.value?.contains(e.target)) {
    isOpen.value = false
  }
}

onMounted(() => document.addEventListener('click', handleClickOutside))
onUnmounted(() => document.removeEventListener('click', handleClickOutside))
</script>

<style scoped>
.cute-select {
  position: relative;
  display: inline-flex;
}

/* ===== 触发器 ===== */
.cute-select-trigger {
  width: 100%;
  display: flex;
  align-items: center;
  gap: 6px;
  cursor: pointer;
  border: none;
  font-weight: 500;
  color: var(--text-secondary);
  background: var(--btn-bg);
  backdrop-filter: blur(12px);
  -webkit-backdrop-filter: blur(12px);
  transition: all 0.3s cubic-bezier(0.4, 0, 0.2, 1);
  white-space: nowrap;
}
.cute-select-trigger:hover:not(:disabled) {
  background: var(--btn-bg-hover);
  color: var(--text-primary);
  transform: translateY(-2px);
  box-shadow: 0 calc(4px * var(--client-shadow-scale, 1)) calc(12px * var(--client-shadow-scale, 1)) rgba(0, 0, 0, 0.15);
}
.cute-select-trigger:active:not(:disabled) {
  transform: translateY(0);
}
.cute-select.disabled .cute-select-trigger {
  opacity: 0.45;
  cursor: not-allowed;
}

/* 尺寸 md */
.size-md .cute-select-trigger {
  height: calc(36px + var(--client-control-size-offset, 0px));
  padding: 0 calc(12px + var(--client-spacing-offset, 0px));
  border-radius: calc(12px * var(--client-radius-scale, 1));
  font-size: calc(14px + var(--client-font-offset, 0px));
}
/* 尺寸 sm */
.size-sm .cute-select-trigger {
  height: max(24px, calc(28px + var(--client-control-size-offset, 0px)));
  padding: 0 calc(8px + var(--client-spacing-offset, 0px));
  border-radius: calc(8px * var(--client-radius-scale, 1));
  font-size: calc(14px + var(--client-font-offset, 0px));
}
@media (min-width: 640px) {
  .size-sm .cute-select-trigger {
    height: calc(36px + var(--client-control-size-offset, 0px));
    padding: 0 calc(12px + var(--client-spacing-offset, 0px));
    border-radius: calc(12px * var(--client-radius-scale, 1));
    font-size: calc(14px + var(--client-font-offset, 0px));
  }
}

/* 触发器 icon/color 标记(选中项) */
.cute-select-marker-icon {
  width: 14px;
  height: 14px;
  flex-shrink: 0;
}
.cute-select-marker-dot {
  width: 8px;
  height: 8px;
  border-radius: 50%;
  flex-shrink: 0;
}
.cute-select-chip {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  padding: 1px 8px;
  border-radius: calc(6px * var(--client-radius-scale, 1));
  min-width: 0;
  max-width: 100%;
}
.cute-select-chip-label {
  color: #fff;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

/* label 超长截断(配合 trigger nowrap + 父级约束宽度出省略号) */
.cute-select-label {
  flex: 1;
  min-width: 0;
  overflow: hidden;
  text-overflow: ellipsis;
}

/* placeholder 样式 */
.cute-select-label.is-placeholder {
  color: var(--text-muted);
}

/* 箭头 */
.cute-select-arrow {
  width: 14px;
  height: 14px;
  flex-shrink: 0;
  opacity: 0.5;
  transition: transform 0.25s cubic-bezier(0.4, 0, 0.2, 1);
}
.cute-select-arrow.open {
  transform: rotate(180deg);
}
</style>

<style>
/* ===== 面板(Teleport 到 body,不能 scoped) ===== */
.cute-select-panel {
  z-index: 9999;
  border-radius: calc(12px * var(--client-radius-scale, 1));
  /* 下拉面板常悬浮在弹窗(bg-black/50 遮罩)之上,用高不透明度的 dialog 背景,避免透出遮罩看不清选项 */
  background: var(--glass-bg-dialog, var(--glass-bg));
  backdrop-filter: var(--glass-blur);
  -webkit-backdrop-filter: var(--glass-blur);
  border: calc(1px * var(--client-border-scale, 1)) solid var(--glass-border);
  box-shadow: 0 calc(8px * var(--client-shadow-scale, 1)) calc(24px * var(--client-shadow-scale, 1)) rgba(0, 0, 0, 0.2);
  padding: 4px;
}

.cute-select-options {
  max-height: 200px;
  overflow-y: auto;
  display: flex;
  flex-direction: column;
  gap: 2px;
}

/* searchable 搜索框 */
.cute-select-search {
  width: 100%;
  box-sizing: border-box;
  margin-bottom: 4px;
  padding: calc(8px + var(--client-spacing-offset, 0px)) calc(12px + var(--client-spacing-offset, 0px));
  border-radius: calc(8px * var(--client-radius-scale, 1));
  border: calc(1px * var(--client-border-scale, 1)) solid var(--glass-border);
  background: transparent;
  color: var(--text-primary);
  font-size: calc(14px + var(--client-font-offset, 0px));
  outline: none;
}
.cute-select-search::placeholder {
  color: var(--text-muted);
}

/* 分组标题 */
.cute-select-group {
  padding: 6px 10px 2px;
  font-size: calc(14px + var(--client-font-offset, 0px));
  font-weight: 600;
  color: var(--text-muted);
  user-select: none;
}
.cute-select-group:not(:first-child) {
  margin-top: 4px;
  border-top: calc(1px * var(--client-border-scale, 1)) solid var(--glass-border);
  padding-top: 8px;
}

/* 截断提示 */
.cute-select-more {
  padding: 8px 12px;
  font-size: calc(14px + var(--client-font-offset, 0px));
  color: var(--text-muted);
  text-align: center;
}

/* 滚动条 */
.cute-select-options::-webkit-scrollbar {
  width: 4px;
}
.cute-select-options::-webkit-scrollbar-track {
  background: transparent;
}
.cute-select-options::-webkit-scrollbar-thumb {
  background: var(--text-muted);
  border-radius: 4px;
}

/* ===== 选项 ===== */
.cute-select-option {
  display: flex;
  align-items: center;
  gap: 8px;
  padding: 6px 10px;
  border-radius: calc(8px * var(--client-radius-scale, 1));
  border: none;
  background: transparent;
  color: var(--text-secondary);
  font-size: calc(14px + var(--client-font-offset, 0px));
  cursor: pointer;
  white-space: nowrap;
  transition: all 0.15s ease;
}
.cute-select-option:hover {
  background: var(--btn-bg-hover);
  color: var(--text-primary);
}
/* 选中项做实:用主题激活背景(与 tab pill 同源),避免仅靠文字色/小圆点在半透明面板里看不出选中 */
.cute-select-option.active {
  background: var(--btn-bg-active);
  color: var(--btn-active-color);
}
.cute-select-option.active:hover {
  background: var(--btn-bg-active);
  color: var(--btn-active-color);
}
/* 逐项禁用:置灰 + 禁用光标,并压掉 hover 高亮(否则看着仍像可点) */
.cute-select-option.is-disabled {
  opacity: 0.45;
  cursor: not-allowed;
}
.cute-select-option.is-disabled:hover {
  background: transparent;
  color: var(--text-secondary);
}

/* 面板尺寸跟随 trigger */
.size-md .cute-select-option {
  font-size: calc(14px + var(--client-font-offset, 0px));
  padding: calc(8px + var(--client-spacing-offset, 0px)) calc(12px + var(--client-spacing-offset, 0px));
}
.size-sm .cute-select-option {
  font-size: calc(14px + var(--client-font-offset, 0px));
  padding: calc(5px + var(--client-spacing-offset, 0px)) calc(8px + var(--client-spacing-offset, 0px));
}
@media (min-width: 640px) {
  .size-sm .cute-select-option {
    font-size: calc(14px + var(--client-font-offset, 0px));
    padding: calc(6px + var(--client-spacing-offset, 0px)) calc(10px + var(--client-spacing-offset, 0px));
  }
}

/* 选项 icon/color 标记(面板 Teleport 到 body,非 scoped) */
.cute-select-panel .cute-select-marker-icon {
  width: 14px;
  height: 14px;
  flex-shrink: 0;
}
.cute-select-panel .cute-select-marker-dot {
  width: 8px;
  height: 8px;
  border-radius: 50%;
  flex-shrink: 0;
}
.cute-select-panel .cute-select-chip {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  padding: 1px 8px;
  border-radius: calc(6px * var(--client-radius-scale, 1));
  min-width: 0;
  max-width: 100%;
}
.cute-select-panel .cute-select-chip-label {
  color: #fff;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

/* 选中圆点 */
.cute-select-dot {
  width: 6px;
  height: 6px;
  border-radius: 50%;
  background: var(--accent);
  opacity: 0;
  transform: scale(0);
  transition: all 0.2s cubic-bezier(0.4, 0, 0.2, 1);
  flex-shrink: 0;
}
.cute-select-dot.visible {
  opacity: 1;
  transform: scale(1);
}

/* ===== 过渡动画 ===== */
.cute-dropdown-enter-active,
.cute-dropdown-leave-active {
  transition: all 0.15s ease;
}
.cute-dropdown-enter-from,
.cute-dropdown-leave-to {
  opacity: 0;
  transform: translateY(-4px);
}
</style>

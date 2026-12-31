<template>
  <div ref="root" v-bind="attrs" class="el-table virtual-table virtual-table-watermarked virtual-table-control-scope" :class="[`el-table--${size || app.size}`, { 'is-mobile': isMobile, 'el-table--border': border, 'is-striped': stripe || preferences.tableStyle === 'striped', 'is-strong-hover': preferences.tableHover === 'strong' }]" :style="rootStyle">
    <VirtualTableColumns :render-columns="slots.default" />
    <div class="el-table__body-wrapper h-full min-h-0">
      <div ref="scroller" class="el-scrollbar__wrap virtual-table-scroll" @scroll.passive="handleScroll">
        <table class="el-table__body" :style="{ width: `${tableWidth}px` }" :aria-rowcount="visibleRows.length + headerRows.length">
          <colgroup><col v-for="column in columns" :key="column.id" :style="{ width: `${column.realWidth}px` }" /></colgroup>
          <thead ref="header">
            <template v-if="showHeader">
              <tr v-for="(headings, headerIndex) in headerRows" :key="headerIndex">
                <th v-for="heading in headings" :key="heading.column.id" :data-column-id="heading.column.id" scope="col" :colspan="heading.colspan" :rowspan="heading.rowspan" :class="headerClass(heading.column)" :style="headerStyle(heading.column, headerIndex)" :aria-sort="ariaSort(heading.column)">
                  <div class="cell">
                    <el-checkbox v-if="heading.column.type === 'selection'" :model-value="allSelected" :indeterminate="partlySelected" :disabled="!selectableRows.length" aria-label="选择本页全部记录" @change="selectPage" />
                    <button v-else-if="heading.column.sortable" type="button" class="virtual-table-sort" @click="toggleSort(heading.column)">
                      <VirtualTableCell :column="heading.column" :scope="{ column: heading.column, $index: headerIndex }" header />
                      <span class="caret-wrapper" aria-hidden="true"><i class="sort-caret ascending" :class="{ active: isColumnSorted(heading.column, 'ascending') }" /><i class="sort-caret descending" :class="{ active: isColumnSorted(heading.column, 'descending') }" /></span>
                    </button>
                    <VirtualTableCell v-else :column="heading.column" :scope="{ column: heading.column, $index: headerIndex }" header />
                  </div>
                </th>
              </tr>
            </template>
            <tr v-if="showSummary" class="el-table__footer virtual-table-summary">
              <td v-for="(column, index) in columns" :key="column.id" :class="columnClass(column)" :style="columnStyle(column)"><div class="cell"><SummaryValue :value="summaryValues[index]" /></div></td>
            </tr>
          </thead>
          <template v-for="item in virtualRows" :key="item.key">
            <tbody v-if="item.gap > 0" class="virtual-table-spacer" aria-hidden="true"><tr><td :colspan="columns.length" :style="{ height: `${item.gap}px` }" /></tr></tbody>
            <tbody :ref="measureElement" v-bind="rowAttrs(item)" class="virtual-table-row-group" :data-row-key="String(item.key)" :data-row-index="item.index">
              <tr v-bind="rowAttrsFor(visibleRows[item.index].row, item.index)" class="el-table__row" :class="rowClasses(visibleRows[item.index], item.index)" :style="resolve(rowStyle, { row: visibleRows[item.index].row, rowIndex: item.index })" :data-row-key="String(item.key)" :data-row-id="item.key" :data-row-index="item.index" :aria-rowindex="item.index + headerRows.length + 1" @click="handleRowClick($event, visibleRows[item.index].row)" @dblclick="emit('row-dblclick', visibleRows[item.index].row, eventColumn($event), $event)" @keydown="emit('row-keydown', visibleRows[item.index].row, $event)" @contextmenu="handleRowContextmenu($event, visibleRows[item.index].row)" @mouseenter="emit('row-mouse-enter', visibleRows[item.index].row, undefined, $event)" @mouseleave="emit('row-mouse-leave', visibleRows[item.index].row, undefined, $event)">
                <td v-for="(column, columnIndex) in columns" :key="column.id" :class="cellClasses(visibleRows[item.index].row, item.index, column, columnIndex)" :style="cellStyles(visibleRows[item.index].row, item.index, column, columnIndex)" @click="emit('cell-click', visibleRows[item.index].row, column, $event.currentTarget, $event)" @dblclick="emit('cell-dblclick', visibleRows[item.index].row, column, $event.currentTarget, $event)">
                  <div class="cell" :class="{ 'virtual-table-ellipsis': column.showOverflowTooltip, 'virtual-table-wrap': column.wrapContent, 'virtual-table-tree-cell': treeColumn?.id === column.id }" :title="overflowText(visibleRows[item.index].row, column)">
                    <el-checkbox v-if="column.type === 'selection'" :model-value="selected.has(item.key)" :disabled="!isSelectable(visibleRows[item.index].row, item.index)" aria-label="选择记录" @click.stop @change="value => selectRow(visibleRows[item.index].row, value)" />
                    <template v-else-if="column.type === 'expand'"><button v-if="!column.className?.includes('tbl-expand-hidden')" class="virtual-table-expand" type="button" :aria-expanded="expanded.has(item.key)" aria-label="展开详情" @click.stop="toggleRowExpansion(visibleRows[item.index].row)">{{ expanded.has(item.key) ? '▾' : '▸' }}</button></template>
                    <template v-else-if="column.type === 'index'">
                      <VirtualTableCell v-if="column.slots.default" :column="column" :scope="{ row: visibleRows[item.index].row, column, $index: item.index, cellIndex: columnIndex }" />
                      <template v-else>{{ typeof column.index === 'function' ? column.index(item.index) : item.index + (column.index ?? 1) }}</template>
                    </template>
                    <template v-else>
                      <span v-if="treeColumn?.id === column.id" class="virtual-table-tree-indent" :style="{ width: `${visibleRows[item.index].depth * indent}px` }" />
                      <button v-if="treeColumn?.id === column.id && visibleRows[item.index].hasChildren" class="virtual-table-expand" type="button" :aria-expanded="expanded.has(item.key)" aria-label="展开子项" @click.stop="toggleRowExpansion(visibleRows[item.index].row)">{{ expanded.has(item.key) ? '▾' : '▸' }}</button>
                      <span v-else-if="treeColumn?.id === column.id" class="virtual-table-tree-placeholder" />
                      <VirtualTableCell :column="column" :scope="{ row: visibleRows[item.index].row, column, $index: item.index, cellIndex: columnIndex, expanded: expanded.has(item.key) }" />
                    </template>
                  </div>
                </td>
              </tr>
              <tr v-if="expandColumn && expanded.has(item.key)" class="virtual-table-expanded-row"><td :colspan="columns.length" class="el-table__expanded-cell"><VirtualTableCell :column="expandColumn" :scope="{ row: visibleRows[item.index].row, column: expandColumn, $index: item.index, expanded: true }" /></td></tr>
            </tbody>
          </template>
          <tbody v-if="endGap > 0" class="virtual-table-spacer" aria-hidden="true"><tr><td :colspan="columns.length" :style="{ height: `${endGap}px` }" /></tr></tbody>
          <tbody v-if="!visibleRows.length" class="virtual-table-empty"><tr><td :colspan="Math.max(1, columns.length)"><slot name="empty"><div class="py-6 text-center text-sm text-[var(--el-text-color-secondary)] select-none">{{ emptyText }}</div></slot></td></tr></tbody>
          <tbody v-if="slots.append"><tr><td :colspan="columns.length"><slot name="append" /></td></tr></tbody>
        </table>
      </div>
    </div>
  </div>
</template>

<script setup>
import { computed, defineComponent, markRaw, onBeforeUnmount, onMounted, onUpdated, provide, ref, shallowReactive, shallowRef, useAttrs, useSlots, watch } from 'vue'
import get from 'lodash/get.js'

import { useVirtualRows } from '@/shared/libs/use_virtual_rows.js'
import { measureTableAvailableHeight, tableViewportAncestors } from '@/shared/libs/table_viewport.js'
import { createTableMeasurementCache } from '@/shared/libs/table_measurement_cache.js'
import '@/shared/styles/virtual_table.css'
import { beginTableRender } from '@/shared/libs/frontend_observability.js'
import useAppStore, { MOBILE_WIDTH } from '@/admin/store/modules/app.js'
import { useAdminDisplay } from '@/admin/libs/display.js'
import { VIRTUAL_TABLE, flattenTableRows, resolveSortColumn, sortTableRows, tableHeaderRows } from '@/admin/libs/virtual_table_model.js'
import { MAX_AUTO_SINGLE_LINE_WIDTH, measureActionCell, measureDateTimeCell, measureSingleLineCell } from '@/admin/libs/virtual_table_layout.js'
import '@/admin/assets/styles/virtual_table_controls.scss'
import VirtualTableCell from './virtual_table_cell.vue'
import VirtualTableColumns from './virtual_table_columns.vue'

defineOptions({ name: 'VirtualTable', inheritAttrs: false })
const props = defineProps({
  data: { type: Array, default: () => [] },
  rowKey: [String, Function],
  height: [Number, String],
  maxHeight: [Number, String],
  size: String,
  border: Boolean,
  stripe: Boolean,
  fit: { type: Boolean, default: false },
  showHeader: { type: Boolean, default: true },
  emptyText: { type: String, default: '暂无数据' },
  defaultSort: Object,
  rowClassName: [String, Function],
  cellClassName: [String, Function],
  cellStyle: [Object, Function],
  headerCellClassName: [String, Function],
  headerCellStyle: [Object, Function],
  rowStyle: [Object, Function],
  rowAttrs: Function,
  highlightCurrentRow: Boolean,
  currentRowKey: [String, Number],
  expandRowKeys: Array,
  defaultExpandAll: Boolean,
  treeProps: Object,
  indent: { type: Number, default: 16 },
  showSummary: Boolean,
  summaryMethod: Function,
  sumText: { type: String, default: '合计' },
  estimateRowHeight: { type: Number, default: 80 },
})
const emit = defineEmits(['selection-change', 'select', 'select-all', 'sort-change', 'expand-change', 'current-change', 'row-click', 'row-dblclick', 'row-keydown', 'row-contextmenu', 'cell-click', 'cell-dblclick', 'row-mouse-enter', 'row-mouse-leave', 'scroll'])
const attrs = useAttrs()
const slots = useSlots()
const app = useAppStore()
const { preferences } = useAdminDisplay()
const root = ref(null)
const scroller = ref(null)
const header = ref(null)
const headerHeight = ref(40)
const availableWidth = ref(0)
const availableHeight = ref(400)
const viewportHeight = ref(window.innerHeight)
const viewportWidth = ref(window.innerWidth)
const isMobile = computed(() => viewportWidth.value < MOBILE_WIDTH)
const scrollbarWidth = ref(0)
const scrollbarHeight = ref(0)
const rootBorderWidth = ref(0)
const rootBorderHeight = ref(0)
const currentKey = ref(props.currentRowKey)
const selected = shallowReactive(new Map())
const expanded = shallowReactive(new Set(props.expandRowKeys ?? []))
const records = shallowRef([])
const measuredWidths = shallowRef(new Map())
const desktopWidths = shallowRef(new Map())
let columnCounter = 0
const orderColumns = () => {
  const ordered = [...records.value].sort((a, b) => {
    if (!a.element.value || !b.element.value) return 0
    return a.element.value.compareDocumentPosition(b.element.value) & Node.DOCUMENT_POSITION_FOLLOWING ? -1 : 1
  })
  if (ordered.some((record, index) => record !== records.value[index])) records.value = ordered
}
provide(VIRTUAL_TABLE, {
  nextColumnId: () => `virtual-column-${++columnCounter}`,
  register: record => { records.value = [...records.value, record] },
  unregister: id => { records.value = records.value.filter(record => record.id !== id) },
  orderColumns,
})
const columnTree = computed(() => {
  const columns = new Map(records.value.map(record => [record.id, { ...record.props, id: record.id, property: record.props.prop, slots: record.slots, children: [] }]))
  const roots = []
  for (const record of records.value) {
    const column = columns.get(record.id)
    const parent = columns.get(record.parentId)
    if (parent) {
      if (!parent.group) throw new Error('Nested VirtualTableColumn requires group on its parent')
      parent.children.push(column)
    } else roots.push(column)
  }
  return roots
})
const baseColumns = computed(() => {
  const leaves = []
  const visit = (column, fixed) => {
    const action = /^(?:操作|业务操作|查看|测试)$/.test(column.label ?? '')
    const resolved = { ...column, fixed: column.fixed || fixed, className: action && !column.className?.includes('table-action-cell') ? [column.className, 'table-action-cell'].filter(Boolean).join(' ') : column.className }
    if (column.group) column.children.forEach(child => visit(child, resolved.fixed))
    else leaves.push(resolved)
  }
  columnTree.value.forEach(column => visit(column, false))
  return leaves
})
const pixelWidth = value => value == null ? 0 : Number.parseFloat(value) || 0
const columns = computed(() => {
  const definitions = baseColumns.value.map(column => {
    const hidden = column.className?.includes('tbl-expand-hidden')
    const fallback = hidden ? 0 : column.type === 'selection' ? 56 : column.type === 'expand' || column.type === 'index' ? 48 : 80
    const measured = measuredWidths.value.get(column.id) ?? 0
    const preferred = hidden ? 0 : Math.max(pixelWidth(column.width), pixelWidth(column.minWidth), column.width == null && column.minWidth == null ? fallback : 0, measured)
    const minimum = column.width != null && column.minWidth != null ? Math.max(pixelWidth(column.minWidth), measured) : preferred
    const hasExplicitWidth = column.width != null
    const hasDeclaredWidth = column.width != null || column.minWidth != null
    return { ...column, hasExplicitWidth, hasDeclaredWidth, preferred, minimum, measured, wrapContent: measured >= MAX_AUTO_SINGLE_LINE_WIDTH && !column.showOverflowTooltip }
  })
  const minimum = definitions.reduce((sum, column) => sum + column.minimum, 0)
  const preferred = definitions.reduce((sum, column) => sum + column.preferred, 0)
  const innerAvailableWidth = Math.max(0, availableWidth.value - rootBorderWidth.value - scrollbarWidth.value)
  const target = Math.max(minimum, Math.min(innerAvailableWidth, preferred))
  const flexible = preferred - minimum
  const resolved = definitions.map(column => {
    const desktop = flexible ? column.minimum + Math.floor((target - minimum) * (column.preferred - column.minimum) / flexible) : column.preferred
    const desktopSnapshot = desktopWidths.value.get(column.id)
    return { ...column, realWidth: isMobile.value ? (desktopSnapshot != null ? Math.max(desktopSnapshot, column.measured) : column.preferred) : desktop }
  })
  if (!isMobile.value && resolved.length) {
    resolved.at(-1).realWidth += target - resolved.reduce((sum, column) => sum + column.realWidth, 0)
  }
  return resolved.map(column => ({ ...column, width: column.realWidth }))
})
const widthMap = computed(() => new Map(columns.value.map(column => [column.id, column.realWidth])))
const headerTree = computed(() => {
  const visit = (column, inheritedFixed) => {
    const fixed = column.fixed || inheritedFixed
    const children = column.children.map(child => visit(child, fixed))
    return { ...column, fixed, children, realWidth: children.length ? children.reduce((sum, child) => sum + child.realWidth, 0) : widthMap.value.get(column.id) ?? 0 }
  }
  return columnTree.value.map(column => visit(column, false))
})
const headerRows = computed(() => tableHeaderRows(headerTree.value))
const tableWidth = computed(() => columns.value.reduce((sum, column) => sum + column.realWidth, 0))
const expandColumn = computed(() => columns.value.find(column => column.type === 'expand'))
const treeColumn = computed(() => props.treeProps ? columns.value.find(column => column.type === 'default') : undefined)
const selectionColumn = computed(() => columns.value.find(column => column.type === 'selection'))
const rowIdentities = new WeakMap()
let rowCounter = 0
const getRowKey = (row, index) => {
  if (typeof props.rowKey === 'function') return props.rowKey(row)
  if (props.rowKey) return get(row, props.rowKey)
  if (row === null || typeof row !== 'object') return `${typeof row}:${String(row)}:${index ?? props.data.indexOf(row)}`
  if (!rowIdentities.has(row)) rowIdentities.set(row, `virtual-row-${++rowCounter}`)
  return rowIdentities.get(row)
}
const rows = computed(() => markRaw([...props.data]))
const sortColumnId = ref(null)
const sortProp = ref(props.defaultSort?.prop)
const sortOrder = ref(props.defaultSort?.order ?? null)
const sortColumn = computed(() => resolveSortColumn(columns.value, { columnId: sortColumnId.value, prop: sortProp.value, order: sortOrder.value }))
const sortItems = items => sortTableRows(items, sortColumn.value, sortOrder.value, get)
const visibleRows = computed(() => markRaw(flattenTableRows({ data: rows.value, childrenKey: props.treeProps?.children ?? (props.treeProps ? 'children' : undefined), expanded, getKey: getRowKey, sort: sortItems })))
const allRows = computed(() => {
  if (!props.treeProps) return rows.value
  const output = []
  const childrenKey = props.treeProps.children ?? 'children'
  const visit = items => { for (const row of items) { output.push(row); if (row[childrenKey]?.length) visit(row[childrenKey]) } }
  visit(rows.value)
  return output
})
const { virtualRows, endGap, totalSize, measureElement, rowAttrs, scrollToIndex, scrollToOffset, activeKey, virtualizer } = useVirtualRows({
  rows: visibleRows, scroller, root, getRowKey: record => record.key, headerHeight, estimateSize: () => props.estimateRowHeight,
})
const cssDimension = value => typeof value === 'number' || /^\d+(\.\d+)?$/.test(value) ? `${value}px` : value
const naturalHeight = computed(() => rows.value.length ? Math.ceil(totalSize.value + headerHeight.value + scrollbarHeight.value + rootBorderHeight.value + 2) : 180)
const rootStyle = computed(() => {
  const cap = isMobile.value ? Math.round(viewportHeight.value * .8) : availableHeight.value
  const height = props.height != null ? cssDimension(props.height) : props.maxHeight != null ? `min(${Math.ceil(naturalHeight.value)}px, ${cssDimension(props.maxHeight)})` : `${Math.min(Math.ceil(naturalHeight.value), cap)}px`
  const maxHeight = props.height == null && props.maxHeight != null ? cssDimension(props.maxHeight) : isMobile.value ? (props.maxHeight != null ? cssDimension(props.maxHeight) : undefined) : props.maxHeight != null ? `min(${cssDimension(props.maxHeight)}, ${availableHeight.value}px)` : `${availableHeight.value}px`
  return { height, maxHeight, width: tableWidth.value ? `${tableWidth.value + scrollbarWidth.value + rootBorderWidth.value}px` : '100%', maxWidth: '100%' }
})
const isSelectable = (row, index) => !selectionColumn.value?.selectable || selectionColumn.value.selectable(row, index)
const selectableRows = computed(() => allRows.value.filter(isSelectable))
const selectedOnPage = computed(() => selectableRows.value.filter(row => selected.has(getRowKey(row))).length)
const allSelected = computed(() => selectableRows.value.length > 0 && selectedOnPage.value === selectableRows.value.length)
const partlySelected = computed(() => selectedOnPage.value > 0 && !allSelected.value)
const getSelectionRows = () => [...selected.values()]
const selectionChanged = () => emit('selection-change', getSelectionRows())
const clearSelection = () => { selected.clear(); selectionChanged() }
const toggleRowSelection = (row, value = !selected.has(getRowKey(row)), ignoreSelectable = true) => {
  if (!ignoreSelectable && !isSelectable(row, allRows.value.indexOf(row))) return
  const key = getRowKey(row)
  if (value === selected.has(key)) return
  if (value) selected.set(key, row)
  else selected.delete(key)
  selectionChanged()
}
const selectRow = (row, value) => { toggleRowSelection(row, value, false); emit('select', getSelectionRows(), row) }
const selectPage = value => {
  for (const row of selectableRows.value) {
    if (value) selected.set(getRowKey(row), row)
    else selected.delete(getRowKey(row))
  }
  emit('select-all', getSelectionRows())
  selectionChanged()
}
const toggleAllSelection = () => selectPage(!allSelected.value)
const sort = (prop, order) => {
  const column = prop != null && prop !== '' ? columns.value.find(item => item.sortable && item.property === prop) : undefined
  sortColumnId.value = order && column ? column.id : null
  sortProp.value = prop
  sortOrder.value = order
  emit('sort-change', { column, prop, order })
}
const clearSort = () => { sortColumnId.value = null; sortProp.value = undefined; sortOrder.value = null }
const isColumnSorted = (column, order) => Boolean(column?.sortable) && sortColumn.value?.id === column.id && (order ? sortOrder.value === order : Boolean(sortOrder.value))
const toggleSort = column => {
  const orders = column.sortOrders
  const current = isColumnSorted(column) ? sortOrder.value : null
  const nextOrder = orders[(orders.indexOf(current) + 1) % orders.length]
  sortColumnId.value = nextOrder ? column.id : null
  sortProp.value = nextOrder ? column.property : undefined
  sortOrder.value = nextOrder
  emit('sort-change', { column, prop: column.property, order: nextOrder })
}
const toggleRowExpansion = (row, value = !expanded.has(getRowKey(row))) => {
  const key = getRowKey(row)
  if (value) expanded.add(key)
  else expanded.delete(key)
  emit('expand-change', row, props.treeProps ? value : allRows.value.filter(item => expanded.has(getRowKey(item))))
}
const setCurrentRow = row => {
  const previous = allRows.value.find(item => getRowKey(item) === currentKey.value)
  currentKey.value = row ? getRowKey(row) : undefined
  if (previous !== row) emit('current-change', row, previous)
}
const eventColumn = event => columns.value[event.target.closest('td')?.cellIndex]
const handleRowClick = (event, row) => { setCurrentRow(row); emit('row-click', row, eventColumn(event), event) }
const handleRowContextmenu = (event, row) => emit('row-contextmenu', row, eventColumn(event), event)
const handleScroll = event => emit('scroll', { scrollTop: event.target.scrollTop, scrollLeft: event.target.scrollLeft })
const resolve = (value, scope) => typeof value === 'function' ? value(scope) : value
const rowAttrsFor = (row, rowIndex) => props.rowAttrs?.({ row, rowIndex })
const columnClass = column => [column.className, { 'el-table-column--selection': column.type === 'selection', 'is-fixed-left': !isMobile.value && (column.fixed === true || column.fixed === 'left'), 'is-fixed-right': !isMobile.value && column.fixed === 'right' }]
const fixedOffset = column => {
  const ids = column.children?.length ? leafIds(column) : [column.id]
  const first = columns.value.findIndex(item => ids.includes(item.id))
  const last = columns.value.findLastIndex(item => ids.includes(item.id))
  if (column.fixed === 'right') return columns.value.slice(last + 1).filter(item => item.fixed === 'right').reduce((sum, item) => sum + item.realWidth, 0)
  return columns.value.slice(0, first).filter(item => item.fixed === true || item.fixed === 'left').reduce((sum, item) => sum + item.realWidth, 0)
}
const leafIds = column => column.children.length ? column.children.flatMap(leafIds) : [column.id]
const columnStyle = column => ({ textAlign: column.align, ...(!isMobile.value && column.fixed ? { position: 'sticky', [column.fixed === 'right' ? 'right' : 'left']: `${fixedOffset(column)}px` } : {}) })
const headerClass = column => [columnClass(column), column.labelClassName, resolve(props.headerCellClassName, { column, columnIndex: columns.value.findIndex(item => item.id === column.id) })]
const headerStyle = (column, rowIndex) => ({ ...columnStyle(column), textAlign: column.headerAlign || column.align, ...resolve(props.headerCellStyle, { column, rowIndex, columnIndex: columns.value.findIndex(item => item.id === column.id) }) })
const cellClasses = (row, rowIndex, column, columnIndex) => [columnClass(column), resolve(props.cellClassName, { row, rowIndex, column, columnIndex })]
const cellStyles = (row, rowIndex, column, columnIndex) => ({ ...columnStyle(column), ...resolve(props.cellStyle, { row, rowIndex, column, columnIndex }) })
const rowClasses = (record, rowIndex) => [resolve(props.rowClassName, { row: record.row, rowIndex }), { 'is-striped-row': rowIndex % 2, 'is-selected': selected.has(record.key), 'current-row': props.highlightCurrentRow && currentKey.value === record.key }]
const ariaSort = column => column.sortable ? !isColumnSorted(column) ? 'none' : sortOrder.value === 'ascending' ? 'ascending' : 'descending' : undefined
const overflowText = (row, column) => column.showOverflowTooltip && column.property ? String(get(row, column.property) ?? '') : undefined
const SummaryValue = defineComponent({ props: { value: null }, setup: value => () => value.value ?? '' })
const summaryValues = computed(() => {
  if (!props.showSummary) return []
  if (props.summaryMethod) return props.summaryMethod({ columns: columns.value, data: rows.value })
  return columns.value.map((column, index) => {
    if (index === 0) return props.sumText
    const values = rows.value.map(row => Number(get(row, column.property)))
    return values.every(Number.isNaN) ? '' : values.reduce((sum, value) => Number.isNaN(value) ? sum : sum + value, 0)
  })
})
let sharedTextMeasureCtx = null
const getTextMeasureCtx = () => {
  if (!sharedTextMeasureCtx && typeof document !== 'undefined') {
    sharedTextMeasureCtx = document.createElement('canvas').getContext('2d')
  }
  return sharedTextMeasureCtx
}
let observer, renderMeasurement, layoutFrame, cellMeasureFrame, updatedCellTimer
let sbGeomSig = '', sbXFlips = 0, sbYFlips = 0, sbXLocked = 0, sbYLocked = 0
let skipNextUpdatedLayout = false
let headersDirty = true
const cellMeasurements = createTableMeasurementCache((headerChanged) => {
  if (headerChanged) { headersDirty = true; scheduleLayout() }
  else scheduleCellMeasure()
})

const measureVisibleCells = (force = false) => cellMeasurements.measure(() => {
  cellMeasureFrame = undefined
  if (!root.value || !columns.value.length || root.value.getBoundingClientRect().width <= 0) return
  const candidateRowGroups = [...root.value.querySelectorAll('.virtual-table-row-group')].filter((group) =>
    group.closest('.virtual-table') === root.value && (force || !cellMeasurements.has(group)),
  )
  if (!candidateRowGroups.length) return
  const textMeasure = getTextMeasureCtx()
  const widths = new Map(measuredWidths.value)
  let changed = false
  let defaultActionGap
  const getActionGap = () => {
    if (defaultActionGap === undefined) {
      defaultActionGap = parseFloat(getComputedStyle(root.value).getPropertyValue('--admin-action-gap')) || 4
    }
    return defaultActionGap
  }
  const AUTO_SINGLE_LINE_SELECTOR = '[data-inline-text], [data-inline-number], .truncate, .whitespace-nowrap, .el-select'
  for (let colIndex = 0; colIndex < columns.value.length; colIndex++) {
    const column = columns.value[colIndex]
    if (column.className?.includes('tbl-expand-hidden') || ['selection', 'expand', 'index'].includes(column.type)) continue
    const action = column.className?.includes('table-action-cell') || /^(?:操作|业务操作|查看|测试)$/.test(column.label ?? '')
    const dateTime = column.className?.includes('audit-date-time') || /(?:time|date|At)$/i.test(column.property ?? '') || /时间|日期/.test(column.label ?? '')
    const singleLine = column.className?.includes('table-single-line') || treeColumn.value?.id === column.id
    const hasExplicitWidth = Boolean(column.hasExplicitWidth)
    const autoSingleLine = !action && !dateTime && !singleLine && !hasExplicitWidth && column.type === 'default'
    if (!dateTime && !action && !singleLine && !autoSingleLine) continue
    let needed = widths.get(column.id) ?? 0
    const cells = []
    for (const group of candidateRowGroups) {
      const rowEl = group.querySelector(':scope > .el-table__row')
      const td = rowEl?.children[colIndex]
      const cell = td?.querySelector(':scope > .cell')
      if (cell) cells.push(cell)
    }
    if (dateTime) {
      for (const cell of cells) needed = Math.max(needed, measureDateTimeCell(cell, textMeasure))
    } else if (action) {
      const fallbackGap = getActionGap()
      const hasDeclaredWidth = Boolean(column.hasDeclaredWidth)
      for (const cell of cells) needed = Math.max(needed, measureActionCell(cell, textMeasure, { hasDeclaredWidth, fallbackGap }))
    } else if (singleLine || autoSingleLine) {
      for (const cell of cells) {
        if (!singleLine && !column.showOverflowTooltip && !cell.querySelector(AUTO_SINGLE_LINE_SELECTOR)) continue
        needed = Math.max(needed, Math.min(MAX_AUTO_SINGLE_LINE_WIDTH, measureSingleLineCell(cell, textMeasure)))
      }
    }
    if (needed !== (widths.get(column.id) ?? 0)) { widths.set(column.id, needed); changed = true }
  }
  for (const group of candidateRowGroups) cellMeasurements.mark(group)
  if (changed) {
    skipNextUpdatedLayout = true
    measuredWidths.value = widths
  }
})

const syncDesktopWidths = () => {
  if (window.innerWidth < MOBILE_WIDTH) return
  const snapshot = new Map(columns.value.map(column => [column.id, column.realWidth]))
  if (snapshot.size !== desktopWidths.value.size || [...snapshot].some(([key, value]) => desktopWidths.value.get(key) !== value)) {
    desktopWidths.value = snapshot
  }
}

const measureLayout = (forceCells = false) => {
  if (!root.value || !scroller.value || !header.value) return
  if (viewportWidth.value !== window.innerWidth) viewportWidth.value = window.innerWidth
  if (viewportHeight.value !== window.innerHeight) viewportHeight.value = window.innerHeight
  const parent = root.value.parentElement
  if (!parent) return
  const style = getComputedStyle(parent)
  const rootStyleComputed = getComputedStyle(root.value)
  let layoutChanged = false
  const nextBorderW = Math.ceil((parseFloat(rootStyleComputed.borderLeftWidth) || 0) + (parseFloat(rootStyleComputed.borderRightWidth) || 0))
  const nextBorderH = Math.ceil((parseFloat(rootStyleComputed.borderTopWidth) || 0) + (parseFloat(rootStyleComputed.borderBottomWidth) || 0))
  if (nextBorderW !== rootBorderWidth.value) { rootBorderWidth.value = nextBorderW; layoutChanged = true }
  if (nextBorderH !== rootBorderHeight.value) { rootBorderHeight.value = nextBorderH; layoutChanged = true }
  const nextAvailW = Math.floor(parent.clientWidth - parseFloat(style.paddingLeft) - parseFloat(style.paddingRight))
  if (nextAvailW !== availableWidth.value) { availableWidth.value = nextAvailW; layoutChanged = true }
  const nextAvailHeight = measureTableAvailableHeight(root.value, 8)
  if (Math.abs(nextAvailHeight - availableHeight.value) > 1) { availableHeight.value = nextAvailHeight; layoutChanged = true }
  const rawSbW = Math.max(0, scroller.value.offsetWidth - scroller.value.clientWidth)
  const rawSbH = Math.max(0, scroller.value.offsetHeight - scroller.value.clientHeight)
  const geomSig = `${availableWidth.value}:${tableWidth.value}:${rows.value.length}:${columns.value.length}`
  if (geomSig !== sbGeomSig) { sbGeomSig = geomSig; sbXFlips = 0; sbYFlips = 0; sbXLocked = 0; sbYLocked = 0 }
  let nextSbW = rawSbW
  if (sbXLocked) nextSbW = Math.max(sbXLocked, rawSbW)
  else if (rawSbW === 0 && scrollbarWidth.value > 0) { sbXFlips++; if (sbXFlips >= 2) { sbXLocked = scrollbarWidth.value; nextSbW = sbXLocked } }
  let nextSbH = rawSbH
  if (sbYLocked) nextSbH = Math.max(sbYLocked, rawSbH)
  else if (rawSbH === 0 && scrollbarHeight.value > 0) { sbYFlips++; if (sbYFlips >= 2) { sbYLocked = scrollbarHeight.value; nextSbH = sbYLocked } }
  if (nextSbW !== scrollbarWidth.value) { scrollbarWidth.value = nextSbW; layoutChanged = true }
  if (nextSbH !== scrollbarHeight.value) { scrollbarHeight.value = nextSbH; layoutChanged = true }
  const nextHeaderHeight = Math.ceil(header.value.getBoundingClientRect().height)
  if (nextHeaderHeight && nextHeaderHeight !== headerHeight.value) { headerHeight.value = nextHeaderHeight; layoutChanged = true }

  if (headersDirty) {
    const headerRect = header.value.getBoundingClientRect()
    if (headerRect.width > 0 && columns.value.length) {
      const widths = new Map(measuredWidths.value)
      let changed = false
      const headingMap = new Map()
      for (const heading of header.value.querySelectorAll('th .cell')) {
        const colId = heading.closest('th')?.dataset.columnId
        if (colId) headingMap.set(colId, heading)
      }
      const textMeasure = getTextMeasureCtx()
      for (const column of columns.value) {
        if (column.className?.includes('tbl-expand-hidden')) continue
        const heading = headingMap.get(column.id)
        if (!heading) continue
        const needed = Math.max(widths.get(column.id) ?? 0, Math.min(MAX_AUTO_SINGLE_LINE_WIDTH, measureSingleLineCell(heading, textMeasure)))
        if (needed !== (widths.get(column.id) ?? 0)) { widths.set(column.id, needed); changed = true }
      }
      headersDirty = false
      if (changed) { measuredWidths.value = widths; layoutChanged = true }
    }
  }
  if (layoutChanged) skipNextUpdatedLayout = true
  measureVisibleCells(forceCells)
  syncDesktopWidths()
}
const scheduleLayout = () => {
  if (layoutFrame) return
  layoutFrame = requestAnimationFrame(() => { layoutFrame = undefined; measureLayout(false) })
}
const scheduleCellMeasure = (force = false) => {
  if (layoutFrame || cellMeasureFrame) return
  cellMeasureFrame = requestAnimationFrame(() => measureVisibleCells(force))
}
const doLayout = () => {
  headersDirty = true
  cellMeasurements.reset()
  measureLayout(true)
  virtualizer.value.measure()
}
watch(() => props.currentRowKey, value => { currentKey.value = value })
watch(() => props.expandRowKeys, value => { if (value) { expanded.clear(); value.forEach(key => expanded.add(key)) } })
watch(allRows, value => {
  if (props.defaultExpandAll && !props.expandRowKeys) for (const row of value) expanded.add(getRowKey(row))
  const currentRows = new Map(value.map(row => [getRowKey(row), row]))
  let changed = false
  for (const key of selected.keys()) {
    if (currentRows.has(key)) selected.set(key, currentRows.get(key))
    else if (!selectionColumn.value?.reserveSelection) { selected.delete(key); changed = true }
  }
  if (changed) selectionChanged()
}, { immediate: true })
watch(rows, value => {
  renderMeasurement?.cancel()
  renderMeasurement = beginTableRender(value.length)
  void renderMeasurement.end()
  scheduleLayout()
}, { immediate: true })
watch([rows, () => [app.size, app.baseFontSize, preferences.fontFamily, preferences.fontWeight, preferences.interaction]], () => {
  headersDirty = true
  cellMeasurements.reset()
  measuredWidths.value = new Map()
  desktopWidths.value = new Map()
  scheduleLayout()
})
let prevExpandedKeys = new Set()
watch(() => (props.treeProps ? [...expanded] : null), (nextList) => {
  const nextSet = nextList ? new Set(nextList) : new Set()
  const collapsed = [...prevExpandedKeys].some(key => !nextSet.has(key))
  prevExpandedKeys = nextSet
  if (!nextList || !treeColumn.value || !root.value) return
  if (collapsed) {
    headersDirty = true
    cellMeasurements.reset()
    measuredWidths.value = new Map()
    desktopWidths.value = new Map()
    measureLayout(true)
  } else {
    cellMeasurements.reset()
    scheduleCellMeasure(true)
  }
}, { flush: 'post', immediate: true })
watch(baseColumns, () => {
  headersDirty = true
  cellMeasurements.reset()
  scheduleLayout()
}, { flush: 'post' })
watch(virtualRows, () => {
  scheduleCellMeasure(false)
}, { flush: 'post' })
onMounted(() => {
  orderColumns()
  cellMeasurements.observe(scroller.value.querySelector(':scope > table'))
  observer = new ResizeObserver(scheduleLayout)
  for (const element of [root.value, root.value.parentElement, header.value, scroller.value]) observer.observe(element)
  for (const ancestor of tableViewportAncestors(root.value)) {
    observer.observe(ancestor)
  }
  const directParent = root.value.parentElement
  if (directParent) {
    for (const sibling of directParent.children) if (sibling !== root.value) observer.observe(sibling)
  }
  window.addEventListener('resize', scheduleLayout)
  const onFontsLoaded = () => { headersDirty = true; cellMeasurements.reset(); scheduleLayout() }
  document.fonts.addEventListener('loadingdone', onFontsLoaded)
  root.value.__onFontsLoaded = onFontsLoaded
  measureLayout(true)
})
onUpdated(() => {
  if (skipNextUpdatedLayout) { skipNextUpdatedLayout = false; return }
  if (!updatedCellTimer) {
    updatedCellTimer = setTimeout(() => {
      updatedCellTimer = undefined
      scheduleCellMeasure(false)
    }, 80)
  }
})
onBeforeUnmount(() => {
  observer?.disconnect()
  cellMeasurements.disconnect()
  renderMeasurement?.cancel()
  if (layoutFrame) cancelAnimationFrame(layoutFrame)
  if (cellMeasureFrame) cancelAnimationFrame(cellMeasureFrame)
  if (updatedCellTimer) clearTimeout(updatedCellTimer)
  window.removeEventListener('resize', scheduleLayout)
  if (root.value?.__onFontsLoaded) document.fonts.removeEventListener('loadingdone', root.value.__onFontsLoaded)
})
defineExpose({
  columns, clearSelection, toggleRowSelection, getSelectionRows, toggleAllSelection, sort, clearSort, toggleRowExpansion, setCurrentRow, doLayout,
  setScrollTop: top => scrollToOffset(top), setScrollLeft: left => { scroller.value.scrollLeft = left },
  scrollTo: (options, y) => typeof options === 'number' ? scroller.value.scrollTo(options, y) : scroller.value.scrollTo(options),
  scrollToRow: scrollToIndex, scrollToIndex, scrollToOffset, getRowKey,
  getRowIndex: row => visibleRows.value.findIndex(record => record.key === getRowKey(row)),
  getRenderedRows: () => virtualRows.value.map(item => ({ ...item, row: visibleRows.value[item.index].row })),
  activeKey,
})
</script>

<style scoped>
.virtual-table { --virtual-checkbox-size: 32px; --virtual-checkbox-inner: 18px; --virtual-header-padding: 6px; --virtual-header-height: 40px; min-height: 0; flex-shrink: 0; color: var(--el-text-color-regular); background: var(--el-table-bg-color, var(--el-bg-color)); }
.virtual-table.el-table--default { --virtual-checkbox-size: 36px; --virtual-checkbox-inner: 20px; --virtual-header-padding: 6px; --virtual-header-height: 40px; }
.virtual-table.el-table--large { --virtual-checkbox-size: 40px; --virtual-checkbox-inner: 22px; --virtual-header-padding: 8px; --virtual-header-height: 44px; }
.virtual-table-columns { display: none; }
.virtual-table-scroll { height: 100%; overflow: auto; overflow-anchor: none; }
.virtual-table table { table-layout: fixed; border-collapse: separate; border-spacing: 0; font: inherit; }
.virtual-table thead { position: sticky; top: 0; z-index: 4; background: var(--admin-table-header-bg, var(--el-fill-color-light)); }
.virtual-table td { padding: var(--virtual-cell-padding, 12px) 0; vertical-align: middle; border-bottom: 1px solid var(--el-border-color-lighter); }
.virtual-table.el-table--small { --virtual-cell-padding: 8px; --virtual-header-padding: 4px; --virtual-header-height: 36px; }
.virtual-table th { height: var(--virtual-header-height); padding: var(--virtual-header-padding) 0; vertical-align: middle; border-bottom: 1px solid var(--el-border-color-lighter); color: var(--admin-table-header-text, var(--el-text-color-secondary)); font-size: var(--t-table-header-font-size); background: var(--admin-table-header-bg, var(--el-fill-color-light)); }
.virtual-table th .cell { line-height: 1.3; }
.virtual-table th.el-table-column--selection { padding-block: 0; }
.virtual-table th.el-table-column--selection .cell { padding-block: 1px; line-height: 0; }
.virtual-table .cell { min-width: 0; padding-inline: 12px; overflow-wrap: anywhere; white-space: normal; overflow: visible; }
.virtual-table .virtual-table-ellipsis { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.virtual-table .virtual-table-wrap { white-space: normal; overflow-wrap: anywhere; }
.virtual-table .virtual-table-wrap :deep(.whitespace-nowrap:not(.truncate):not(.virtual-table-date-line)) { white-space: normal; overflow-wrap: anywhere; }
.virtual-table tr { --virtual-row-background: var(--el-table-bg-color, var(--el-bg-color)); }
.virtual-table.is-striped .is-striped-row { --virtual-row-background: var(--display-stripe, var(--el-fill-color-lighter)); }
.virtual-table .el-table__row:hover, .virtual-table .el-table__row:focus-within, .virtual-table .current-row { --virtual-row-background: var(--el-table-row-hover-bg-color, var(--el-fill-color-light)); }
.virtual-table.is-strong-hover .el-table__row:hover { --virtual-row-background: var(--display-hover); }
.virtual-table td { background: var(--virtual-row-background); }
.virtual-table.is-striped .el-table__row > td { background: var(--virtual-row-background) !important; }
.virtual-table .is-fixed-left, .virtual-table .is-fixed-right { z-index: 2; }
.virtual-table .is-fixed-right { box-shadow: -8px 0 8px -8px var(--el-border-color); }
.virtual-table .is-fixed-left { box-shadow: 8px 0 8px -8px var(--el-border-color); }
.virtual-table th.is-fixed-left, .virtual-table th.is-fixed-right { z-index: 5; }
.virtual-table.el-table--border td, .virtual-table.el-table--border th { border-right: 1px solid var(--el-border-color-lighter); }
.virtual-table .virtual-table-spacer td { padding: 0 !important; border: 0 !important; line-height: 0; background: var(--el-table-bg-color) !important; }
.virtual-table .el-table-column--selection .cell { padding-inline: 8px; }
.virtual-table.el-table .el-table-column--selection :deep(.el-checkbox) { width: var(--virtual-checkbox-size) !important; min-width: var(--virtual-checkbox-size); height: var(--virtual-checkbox-size) !important; min-height: var(--virtual-checkbox-size); }
.virtual-table.el-table .el-table-column--selection :deep(.el-checkbox__input), .virtual-table.el-table .el-table-column--selection :deep(.el-checkbox__inner) { width: var(--virtual-checkbox-inner) !important; height: var(--virtual-checkbox-inner) !important; }
.virtual-table.el-table .el-table-column--selection :deep(.el-checkbox__inner::after) { width: calc(var(--virtual-checkbox-inner) * .28) !important; height: calc(var(--virtual-checkbox-inner) * .56) !important; }
.virtual-table :deep(.table-action-cell .el-button + .el-button) { margin-left: 0; }
.virtual-table-sort { display: inline-flex; align-items: center; gap: 3px; padding: 2px 6px; margin-inline: -6px; border: 0; background: transparent; color: inherit; font: inherit; font-weight: 600; line-height: 1.3; vertical-align: middle; cursor: pointer; text-align: inherit; }
.virtual-table-sort .sort-caret.ascending.active { border-bottom-color: var(--el-color-primary); }
.virtual-table-sort .sort-caret.descending.active { border-top-color: var(--el-color-primary); }
.virtual-table .virtual-table-tree-cell { display: flex; align-items: center; }
.virtual-table-expand { display: inline-flex; flex-shrink: 0; align-items: center; justify-content: center; width: 24px; min-height: 24px; padding: 0; border: 0; background: transparent; color: inherit; cursor: pointer; font: inherit; }
.virtual-table-tree-indent, .virtual-table-tree-placeholder { display: inline-block; flex-shrink: 0; }
.virtual-table-tree-placeholder { width: 24px; }
.virtual-table .el-table__expanded-cell { padding: 12px; }
.virtual-table .virtual-table-summary td { font-weight: 600; background: var(--admin-table-header-bg, var(--el-fill-color-light)); }
</style>

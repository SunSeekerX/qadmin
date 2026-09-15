import { ref } from 'vue'

// 表格展开+ID 列约定（配合 table_ctrl.scss / TableExpandId）
export const TBL_SELECTION_WIDTH = 56
export const TBL_EXPAND_ID_WIDTH = 56
export const TBL_EXPAND_HIDDEN_CLASS = 'tbl-expand-hidden'
export const TBL_EXPAND_ID_CLASS = 'tbl-expand-id-col'

// 管理 expand-row-keys + 圆形按钮 toggle；row 默认用 row.id 作键
export const useTableExpand = (tableRef, { rowKey = 'id' } = {}) => {
  const expandedRows = ref([])

  const rowKeyOf = (row) => row?.[rowKey]

  const isRowExpanded = (key) => expandedRows.value.includes(key)

  const handleExpandChange = (_row, expanded) => {
    expandedRows.value = expanded.map((row) => rowKeyOf(row))
  }

  const toggleRowExpand = (row) => {
    tableRef.value?.toggleRowExpansion(row)
  }

  return { expandedRows, isRowExpanded, handleExpandChange, toggleRowExpand, rowKeyOf }
}

import { ref } from 'vue'

export const isJsonOrLong = (val) => {
  if (val === null || val === undefined) return false
  const str = String(val)
  return str.length > 100 || str.startsWith('{') || str.startsWith('[')
}

export const truncateText = (val) => {
  const str = String(val)
  return str.length > 80 ? str.slice(0, 80) + '...' : str
}

export const toTextTable = (headers, rows) => {
  const lines = [headers.join(' | '), headers.map((h) => '-'.repeat(h.length)).join(' | ')]
  for (const row of rows) lines.push(headers.map((h) => String(row[h] ?? '')).join(' | '))
  return lines.join('\n')
}

export const useMonitorTableBrowser = ({
  dataQuery,
  tableData,
  currentTable,
  dataTableRef,
  resetDataQuery,
  loadData,
  copyToClipboard,
}) => {
  const handleDataSortChange = ({ prop, order }) => {
    dataQuery.orderByColumn = order ? prop : ''
    dataQuery.isAsc = order || ''
    dataQuery.pageNum = 1
    return loadData()
  }

  const handleDataQuery = () => {
    dataQuery.filterMode = ''
    dataQuery.pageNum = 1
    void loadData()
  }

  const handleDataReset = () => {
    resetDataQuery()
    dataTableRef.value?.clearSort()
    void loadData()
  }

  const onFilterColumnChange = () => { dataQuery.filterValue = '' }

  const cellPreviewVisible = ref(false)
  const cellPreviewTitle = ref('')
  const cellPreviewContent = ref('')

  const previewCell = (colName, val) => {
    cellPreviewTitle.value = colName
    let content = String(val)
    try { const parsed = JSON.parse(content); content = JSON.stringify(parsed, null, 2) } catch { /* 保留非 JSON 原始内容 */ }
    cellPreviewContent.value = content
    cellPreviewVisible.value = true
  }

  const rowDetailVisible = ref(false)
  const rowDetailData = ref([])

  const openRowDetail = (row) => {
    rowDetailData.value = tableData.value.columns.map((col) => ({ column: col, value: row[col] }))
    rowDetailVisible.value = true
  }

  const handleExport = (format) => {
    const cols = tableData.value.columns
    const rows = tableData.value.rows
    if (!rows.length) return

    let content, filename, type
    if (format === 'json') {
      content = JSON.stringify(rows, null, 2)
      filename = `${currentTable.value}.json`
      type = 'application/json'
    } else {
      const escape = (v) => {
        const str = String(v ?? '')
        return str.includes(',') || str.includes('"') || str.includes('\n') ? `"${str.replace(/"/g, '""')}"` : str
      }
      const lines = [cols.join(',')]
      for (const row of rows) lines.push(cols.map((col) => escape(row[col])).join(','))
      content = '\uFEFF' + lines.join('\n')
      filename = `${currentTable.value}.csv`
      type = 'text/csv'
    }
    const blob = new Blob([content], { type })
    const url = URL.createObjectURL(blob)
    const link = document.createElement('a')
    link.href = url
    link.download = filename
    link.click()
    URL.revokeObjectURL(url)
  }

  const copyData = () => {
    const cols = tableData.value.columns
    const rows = tableData.value.rows
    copyToClipboard(`Table: ${currentTable.value} (第 ${dataQuery.pageNum} 页, ${rows.length} 行 / ${tableData.value.total} 总行)\n${toTextTable(cols, rows)}`)
  }

  return {
    handleDataSortChange,
    handleDataQuery,
    handleDataReset,
    onFilterColumnChange,
    cellPreviewVisible,
    cellPreviewTitle,
    cellPreviewContent,
    previewCell,
    rowDetailVisible,
    rowDetailData,
    openRowDetail,
    handleExport,
    copyData,
  }
}

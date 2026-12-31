export const VIRTUAL_TABLE = Symbol('VirtualTable')
export const VIRTUAL_COLUMN = Symbol('VirtualColumn')

// 按列唯一 ID 优先匹配当前排序列; 未指定列 ID(如 defaultSort / 外部 sort(prop, order)) 时仅按非空 prop 匹配可排序列,
// 避免多列 sortable 未传 prop(property === undefined) 时互相串亮或误命中 selection 等不可排序列.
export const resolveSortColumn = (columns, { columnId, prop, order } = {}) => {
  if (!order) return undefined
  if (columnId != null) {
    const byId = columns.find((column) => column.id === columnId && column.sortable)
    if (byId) return byId
  }
  if (prop != null && prop !== '') {
    return columns.find((column) => column.sortable && column.property === prop)
  }
  return undefined
}

export const sortTableRows = (rows, column, order, getValue) => {
  if (!column || column.sortable !== true || !order) return rows
  const direction = order === 'descending' ? -1 : 1
  const sortBy = column.sortBy ? [].concat(column.sortBy) : [column.property]
  const valueOf = (row, by, index) => typeof by === 'function' ? by(row, index) : getValue(row, by)
  return rows.map((row, index) => ({ row, index })).sort((a, b) => {
    let result = 0
    if (column.sortMethod) result = column.sortMethod(a.row, b.row)
    else {
      for (const by of sortBy) {
        const left = valueOf(a.row, by, a.index)
        const right = valueOf(b.row, by, b.index)
        if (left === right) continue
        if (left == null) result = -1
        else if (right == null) result = 1
        else if (typeof left === 'string' && typeof right === 'string') result = left.localeCompare(right, undefined, { numeric: true })
        else result = left > right ? 1 : -1
        if (result) break
      }
    }
    return result * direction || a.index - b.index
  }).map(item => item.row)
}

export const tableHeaderRows = tree => {
  const depthOf = column => column.children.length ? 1 + Math.max(...column.children.map(depthOf)) : 1
  const leafCount = column => column.children.length ? column.children.reduce((sum, child) => sum + leafCount(child), 0) : 1
  const depth = tree.length ? Math.max(...tree.map(depthOf)) : 1
  const rows = Array.from({ length: depth }, () => [])
  const visit = (column, level) => {
    rows[level].push({ column, colspan: leafCount(column), rowspan: column.children.length ? 1 : depth - level })
    column.children.forEach(child => visit(child, level + 1))
  }
  tree.forEach(column => visit(column, 0))
  return rows
}

export const flattenTableRows = ({ data, childrenKey, expanded, getKey, sort }) => {
  const result = []
  const visit = (items, depth) => {
    const sourceIndexes = new Map()
    items.forEach((row, index) => {
      if (!sourceIndexes.has(row)) sourceIndexes.set(row, [])
      sourceIndexes.get(row).push(index)
    })
    for (const row of sort(items)) {
      const key = getKey(row, sourceIndexes.get(row).shift())
      const children = childrenKey ? row[childrenKey] : undefined
      result.push({ row, key, depth, hasChildren: !!children?.length })
      if (children?.length && expanded.has(key)) visit(children, depth + 1)
    }
  }
  visit(data, 0)
  return result
}

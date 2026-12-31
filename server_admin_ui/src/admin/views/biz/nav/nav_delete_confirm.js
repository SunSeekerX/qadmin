// 导航分类删除确认文案构造（行内单删与顶部批删共用，明确分类名称、影响范围及连带删除网站提示）
const formatCategoryLabel = (row) => {
  const name = typeof row?.name === 'string' ? row.name.trim() : ''
  const id = row?.id
  if (name && id != null) return `「${name}」(#${id})`
  if (name) return `「${name}」`
  return `#${id ?? ''}`
}

export const buildNavCategoryDeleteConfirm = (targets) => {
  const rows = (Array.isArray(targets) ? targets : [targets]).filter(Boolean)
  if (rows.length <= 1) {
    const label = rows.length === 1 ? formatCategoryLabel(rows[0]) : '所选分类'
    return `确认删除导航分类${label}？将连带删除该分类下的全部网站，且不可恢复。`
  }
  const maxPreview = 3
  const preview = rows.slice(0, maxPreview).map(formatCategoryLabel).join('、')
  const suffix = rows.length > maxPreview ? `等共 ${rows.length} 个分类` : ''
  return `确认删除已选的 ${rows.length} 个导航分类（${preview}${suffix}）？将连带删除这些分类下的全部网站，且不可恢复。`
}

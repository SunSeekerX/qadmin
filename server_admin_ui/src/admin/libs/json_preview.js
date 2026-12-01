const jsonDelimiters = /"(?:\\[\s\S]|[^"\\])*"|[{}\[\],:]/g

const splitJsonEntries = source => {
  const entries = []
  let depth = 0
  let start = 1
  for (const token of source.matchAll(jsonDelimiters)) {
    const delimiter = token[0]
    if (delimiter === '{' || delimiter === '[') depth++
    else if (delimiter === '}' || delimiter === ']') {
      depth--
      if (depth === 0 && source.slice(start, token.index).trim()) entries.push(source.slice(start, token.index).trim())
    } else if (delimiter === ',' && depth === 1) {
      entries.push(source.slice(start, token.index).trim())
      start = token.index + 1
    }
  }
  return entries
}

export const inspectJsonPreview = value => {
  const source = String(value ?? '').trim()
  if (!source || !['{', '['].includes(source[0])) return null
  try { JSON.parse(source) } catch { return null }
  const isArray = source[0] === '['
  const entries = splitJsonEntries(source).map((entry, index) => {
    const separator = isArray ? null : [...entry.matchAll(jsonDelimiters)].find(token => token[0] === ':')
    const key = isArray ? `[${index}]` : JSON.parse(entry.slice(0, separator.index))
    const raw = isArray ? entry : entry.slice(separator.index + 1).trim()
    const isComplex = raw[0] === '{' || raw[0] === '['
    const valueType = isComplex ? 'object' : raw[0] === '"' ? 'string' : raw === 'null' ? 'null' : ['true', 'false'].includes(raw) ? 'boolean' : 'number'
    const count = isComplex ? splitJsonEntries(raw).length : 0
    return {
      id: index,
      key,
      isComplex,
      valueType,
      meta: isComplex ? raw[0] === '[' ? `[${count}]` : `{${count}}` : '',
      // 原始切片保留大整数、小数精度、重复键及转义，不将 Number 序列化结果冒充原文。
      formatted: isComplex ? raw : '',
      display: isComplex ? '' : raw,
    }
  })
  return { isArray, entries }
}

const dateTimePattern = /\d{4}-\d{2}-\d{2} \d{2}:\d{2}(?::\d{2})?/

// Computed font shorthand can be empty when the theme sets font variants.
// Use the resolved longhands so canvas never keeps its default 10px font.
export const setTableCanvasFont = (context, style) => {
  context.font = `${style.fontStyle} ${style.fontWeight} ${style.fontSize} ${style.fontFamily}`
}

// The date may be a text node after a fixed-width label (Kiro), or nested in
// CopyText. Measure that actual line, including label space and copy controls.
export const measureDateTimeCell = (cell, context) => {
  const walker = document.createTreeWalker(cell, NodeFilter.SHOW_TEXT)
  const lines = new Set()
  while (walker.nextNode()) {
    if (!dateTimePattern.test(walker.currentNode.textContent)) continue
    walker.currentNode.parentElement.classList.add('virtual-table-date-line')
    let line = walker.currentNode.parentElement
    while (line !== cell && /^(?:inline|contents)/.test(getComputedStyle(line).display)) line = line.parentElement
    lines.add(line)
  }
  const textWidth = (text, element, textNode) => {
    const style = getComputedStyle(element)
    const normalized = text.replace(/\s+/g, ' ')
    setTableCanvasFont(context, style)
    const measured = context.measureText(normalized).width + Math.max(0, normalized.length - 1) * (parseFloat(style.letterSpacing) || 0)
    if (!textNode) return measured
    const range = document.createRange()
    range.selectNodeContents(textNode)
    return Math.max(measured, range.getBoundingClientRect().width)
  }
  let width = 0
  for (const line of lines) {
    let lineWidth = 0
    let childCount = 0
    for (const node of line.childNodes) {
      if (node.nodeType === Node.TEXT_NODE) {
        if (!node.textContent.trim()) continue
        childCount++
        lineWidth += textWidth(node.textContent, line, node)
      }
      else if (node.nodeType === Node.ELEMENT_NODE) {
        const nodeStyle = getComputedStyle(node)
        if (nodeStyle.display === 'none') continue
        childCount++
        const copyButton = node.matches('button') ? undefined : node.querySelector('.copy-text button,button.copy-btn')
        const controls = copyButton ? copyButton.getBoundingClientRect().width + (parseFloat(nodeStyle.columnGap) || 4) : 0
        const measured = textWidth(node.textContent.trim(), node) + controls
        const range = document.createRange()
        range.selectNodeContents(node)
        lineWidth += Math.max(node.getBoundingClientRect().width, measured, range.getBoundingClientRect().width) + (parseFloat(nodeStyle.marginLeft) || 0) + (parseFloat(nodeStyle.marginRight) || 0)
      }
    }
    if (getComputedStyle(line).display.includes('flex')) lineWidth += Math.max(0, childCount - 1) * (parseFloat(getComputedStyle(line).columnGap) || 0)
    width = Math.max(width, lineWidth)
  }
  if (!width) return 0
  const style = getComputedStyle(cell)
  return Math.ceil(width + parseFloat(style.paddingLeft) + parseFloat(style.paddingRight) + 4)
}

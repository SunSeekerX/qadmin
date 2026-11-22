const dateTimePattern = /\d{4}-\d{2}-\d{2} \d{2}:\d{2}(?::\d{2})?/

// The date may be a text node after a fixed-width label (Kiro), or nested in
// CopyText. Measure that actual line, including label space and copy controls.
export const measureDateTimeCell = (cell, context) => {
  const walker = document.createTreeWalker(cell, NodeFilter.SHOW_TEXT)
  const lines = new Set()
  while (walker.nextNode()) {
    if (!dateTimePattern.test(walker.currentNode.textContent)) continue
    let line = walker.currentNode.parentElement
    while (line !== cell && /^(?:inline|contents)/.test(getComputedStyle(line).display)) line = line.parentElement
    lines.add(line)
  }
  const textWidth = (text, element) => {
    const style = getComputedStyle(element)
    const normalized = text.replace(/\s+/g, ' ')
    context.font = style.font
    return context.measureText(normalized).width + Math.max(0, normalized.length - 1) * (parseFloat(style.letterSpacing) || 0)
  }
  let width = 0
  for (const line of lines) {
    let lineWidth = 0
    for (const node of line.childNodes) {
      if (node.nodeType === Node.TEXT_NODE) lineWidth += textWidth(node.textContent, line)
      else if (node.nodeType === Node.ELEMENT_NODE) {
        const nodeStyle = getComputedStyle(node)
        if (nodeStyle.display === 'none') continue
        const copyButton = node.matches('button') ? undefined : node.querySelector('.copy-text button,button.copy-btn')
        const controls = copyButton ? copyButton.getBoundingClientRect().width + (parseFloat(nodeStyle.columnGap) || 4) : 0
        const measured = textWidth(node.textContent.trim(), node) + controls
        lineWidth += Math.max(node.getBoundingClientRect().width, measured) + (parseFloat(nodeStyle.marginLeft) || 0) + (parseFloat(nodeStyle.marginRight) || 0)
      }
    }
    width = Math.max(width, lineWidth)
  }
  if (!width) return 0
  const style = getComputedStyle(cell)
  return Math.ceil(width + parseFloat(style.paddingLeft) + parseFloat(style.paddingRight) + 4)
}

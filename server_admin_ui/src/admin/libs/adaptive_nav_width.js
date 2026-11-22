import { computed, onBeforeUnmount, onMounted, unref, watch } from 'vue'

// Match SidebarItem's hidden routes and single-child promotion without depending on open DOM submenus.
export const collectVisibleSidebarItems = (routes) => {
  const items = []
  const collect = (route, depth) => {
    if (route.hidden) return
    const children = (route.children || []).filter((child) => !child.hidden)
    const onlyChild = children.length === 1 ? children[0] : route
    const leaf = children.length === 0 || (children.length === 1 && (!onlyChild.children || onlyChild.noShowingChildren))
    if (leaf && !route.alwaysShow) {
      if (onlyChild.meta?.title) items.push({ title: onlyChild.meta.title, depth, icon: onlyChild.meta.icon || route.meta?.icon, submenu: false })
      return
    }
    if (route.meta?.title) items.push({ title: route.meta.title, depth, icon: route.meta.icon, submenu: true })
    for (const child of children) collect(child, depth + 1)
  }
  for (const route of routes) collect(route, 0)
  return items
}

export const calculateSidebarWidth = (items, {
  measureText, fontSize = 14, letterSpacing = 0, density = 1, minWidth = 176, maxWidth = 212,
  iconWidth = fontSize, arrowWidth = 12, measureItem,
}) => {
  let width = minWidth
  for (const item of items) {
    if (measureItem) {
      width = Math.max(width, measureItem(item))
      continue
    }
    const textWidth = measureText(item.title) + Math.max(0, Array.from(item.title).length - 1) * letterSpacing
    const icon = item.icon && item.icon !== '#' ? iconWidth + 8 * density : 0
    const arrow = item.submenu ? arrowWidth + 8 * density : 0
    const padding = (20 + item.depth * 10) * density
    const margins = 16 * density
    width = Math.max(width, textWidth + icon + arrow + padding + margins + 2)
  }
  return Math.min(maxWidth, Math.ceil(width))
}

export const useAdaptiveSidebarWidth = (routes, sidebarRoot) => {
  const items = computed(() => collectVisibleSidebarItems(unref(routes)))
  let frame = 0, observer, root, context, previousValue, previousPriority, appliedValue
  let mounted = false
  const measure = () => {
    const element = unref(sidebarRoot)
    if (!element) return
    const rootStyle = getComputedStyle(root)
    const labels = [...element.querySelectorAll('.menu-title')]
    const menu = element.querySelector('.el-menu')
    const menuStyle = menu ? getComputedStyle(menu) : rootStyle
    const collapsed = menu?.classList.contains('el-menu--collapse')
    const labelStyle = labels.length ? getComputedStyle(labels[0]) : rootStyle
    const referenceSize = Number.parseFloat(rootStyle.getPropertyValue('--admin-font-reference')) || 14
    const density = Number.parseFloat(rootStyle.getPropertyValue('--admin-density-scale')) || 1
    const pixels = (value, fallback) => /^-?[\d.]+px$/.test(value.trim()) ? Number.parseFloat(value) : fallback
    const basePadding = pixels(menuStyle.getPropertyValue('--el-menu-base-level-padding'), 10 * density)
    const levelPadding = pixels(menuStyle.getPropertyValue('--el-menu-level-padding'), 10 * density)
    const menuIconWidth = pixels(menuStyle.getPropertyValue('--el-menu-icon-width'), 24)
    const icon = element.querySelector('.menu-icon')
    const iconStyle = icon ? getComputedStyle(icon) : null
    const rendered = new Map(), kinds = new Map()
    const itemKey = (title, depth, submenu) => `${depth}:${submenu}:${title}`
    if (!collapsed) for (const label of labels) {
      const item = label.closest('.el-menu-item, .el-sub-menu__title')
      if (!item) continue
      const style = getComputedStyle(item)
      const submenu = item.classList.contains('el-sub-menu__title')
      const depth = Number.parseFloat(style.getPropertyValue('--el-menu-level')) || 0
      const metrics = { labelStyle: getComputedStyle(label), style, icon: item.querySelector('.menu-icon') }
      rendered.set(itemKey(label.textContent.trim(), depth, submenu), metrics)
      if (!kinds.has(submenu)) kinds.set(submenu, metrics)
    }
    const width = calculateSidebarWidth(items.value, {
      minWidth: Number.parseFloat(rootStyle.getPropertyValue('--admin-sidebar-min-width')) || 176,
      maxWidth: Number.parseFloat(rootStyle.getPropertyValue('--admin-sidebar-max-width')) || 212,
      measureItem: (item) => {
        const actual = rendered.get(itemKey(item.title, item.depth, item.submenu))
        const representative = actual || kinds.get(item.submenu)
        const textStyle = representative?.labelStyle || labelStyle
        const fontSize = Number.parseFloat(textStyle.fontSize) || referenceSize
        context.font = textStyle.font || `${textStyle.fontWeight} ${fontSize}px ${textStyle.fontFamily}`
        const textWidth = context.measureText(item.title).width + Math.max(0, Array.from(item.title).length - 1) * (Number.parseFloat(textStyle.letterSpacing) || 0)
        const style = representative?.style
        const left = actual ? Number.parseFloat(style.paddingLeft) : basePadding + item.depth * levelPadding
        const right = style ? Number.parseFloat(style.paddingRight) : basePadding + (item.submenu ? menuIconWidth : 0)
        const margins = style ? Number.parseFloat(style.marginLeft) + Number.parseFloat(style.marginRight) : 16 * density
        const currentIcon = actual?.icon || representative?.icon
        const currentIconStyle = currentIcon ? getComputedStyle(currentIcon) : iconStyle
        const iconSpace = item.icon && item.icon !== '#' ? (currentIconStyle ? Number.parseFloat(currentIconStyle.width) + Number.parseFloat(currentIconStyle.marginRight) : menuIconWidth + 8 * density) : 0
        return textWidth + left + right + margins + iconSpace + 2
      },
    })
    const value = `${width}px`
    if (root.style.getPropertyValue('--admin-sidebar-width') === value) return
    appliedValue = value
    root.style.setProperty('--admin-sidebar-width', value)
  }
  const schedule = () => {
    if (!mounted || frame) return
    frame = requestAnimationFrame(() => { frame = 0; measure() })
  }
  // Menu items animate font and spacing changes; the first frame still has the previous metrics.
  const onMenuTransitionEnd = (event) => {
    if (/^(font-size|font-weight|letter-spacing|padding-left|padding-right|margin-left|margin-right)$/.test(event.propertyName)
      && event.target.matches('.el-menu-item, .el-sub-menu__title, .menu-title, .menu-icon')) schedule()
  }
  watch(items, schedule, { flush: 'post' })
  onMounted(() => {
    mounted = true
    root = document.documentElement
    previousValue = root.style.getPropertyValue('--admin-sidebar-width')
    previousPriority = root.style.getPropertyPriority('--admin-sidebar-width')
    context = document.createElement('canvas').getContext('2d')
    observer = new MutationObserver((records) => {
      if (records.some((record) => record.target === root || record.type === 'childList' || record.target.matches('.el-menu, .el-menu-item, .el-sub-menu, .el-sub-menu__title, .menu-title'))) schedule()
    })
    observer.observe(root, { attributes: true, attributeFilter: ['class', 'style', 'data-admin-size', 'data-admin-theme', 'data-theme', 'data-theme-changing', 'data-display-font-family', 'data-display-font-weight'] })
    observer.observe(unref(sidebarRoot), { attributes: true, attributeFilter: ['class', 'style'], childList: true, subtree: true })
    unref(sidebarRoot).addEventListener('transitionend', onMenuTransitionEnd)
    document.fonts.ready.then(schedule)
    document.fonts.addEventListener('loadingdone', schedule)
    window.addEventListener('resize', schedule)
    schedule()
  })
  onBeforeUnmount(() => {
    mounted = false
    cancelAnimationFrame(frame)
    observer?.disconnect()
    unref(sidebarRoot)?.removeEventListener('transitionend', onMenuTransitionEnd)
    document.fonts.removeEventListener('loadingdone', schedule)
    window.removeEventListener('resize', schedule)
    if (root && root.style.getPropertyValue('--admin-sidebar-width') === appliedValue) {
      if (previousValue) root.style.setProperty('--admin-sidebar-width', previousValue, previousPriority)
      else root.style.removeProperty('--admin-sidebar-width')
    }
  })
}

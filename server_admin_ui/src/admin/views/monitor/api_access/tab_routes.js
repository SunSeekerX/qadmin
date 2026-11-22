export const apiAccessViews = [
  { name: 'logs', label: '访问日志' },
  { name: 'settings', label: '监控设置' },
]
const EmptyView = { name: 'ApiAccessView', render: () => null }

export const attachApiAccessChildren = (items, parentPath = '') => {
  for (const item of items) {
    const path = String(item.path ?? '').replace(/\/+$/, '')
    const fullPath = path.startsWith('/') ? path : `${parentPath}/${path}`
    if (item.component && (path === 'api_access' || path.endsWith('/api_access'))) {
      item.redirect = `${fullPath}/logs`
      item.children = [
        ...apiAccessViews.map((view) => ({ path: view.name, component: EmptyView, meta: { title: view.label, activeMenu: fullPath } })),
      ]
      item.meta = { ...item.meta, tagAnchor: true }
      return true
    }
    if (item.children && attachApiAccessChildren(item.children, fullPath)) return true
  }
  return false
}
export const activeApiAccessView = (path) => path.split('/').at(-1) === 'settings' ? 'settings' : 'logs'

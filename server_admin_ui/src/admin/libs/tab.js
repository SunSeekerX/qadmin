import useTagsViewStore from '@/admin/store/modules/tagsView.js'
import router from '@/admin/router/index.js'

// 刷新当前 tab 页签
export const refreshPage = (obj) => {
  const { path, query, matched } = router.currentRoute.value
  if (obj === undefined) {
    matched.forEach((m) => {
      if (m.components && m.components.default && m.components.default.name) {
        if (!['Layout', 'ParentView'].includes(m.components.default.name)) {
          obj = { name: m.components.default.name, path, query }
        }
      }
    })
  }
  return useTagsViewStore().delCachedView(obj).then(() => {
    const { path, query } = obj
    router.replace({ path: '/admin/redirect' + path, query })
  })
}

// 关闭当前 tab 页签，打开新页签
export const closeOpenPage = (obj) => {
  useTagsViewStore().delView(router.currentRoute.value)
  if (obj !== undefined) return router.push(obj)
}

// 关闭指定 tab 页签
export const closePage = (obj) => {
  if (obj === undefined) {
    return useTagsViewStore().delView(router.currentRoute.value).then(({ visitedViews }) => {
      const latestView = visitedViews.slice(-1)[0]
      if (latestView) return router.push(latestView.fullPath)
      return router.push('/admin/dashboard')
    })
  }
  return useTagsViewStore().delView(obj)
}

export const closeAllPage = () => useTagsViewStore().delAllViews()
export const closeLeftPage = (obj) => useTagsViewStore().delLeftTags(obj || router.currentRoute.value)
export const closeRightPage = (obj) => useTagsViewStore().delRightTags(obj || router.currentRoute.value)
export const closeOtherPage = (obj) => useTagsViewStore().delOthersViews(obj || router.currentRoute.value)
export const openPage = (url) => router.push(url)
export const updatePage = (obj) => useTagsViewStore().updateVisitedView(obj)

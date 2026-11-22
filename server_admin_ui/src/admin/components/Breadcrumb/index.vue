<template>
  <el-breadcrumb ref="breadcrumbRef" class="app-breadcrumb" separator="/">
    <transition-group name="breadcrumb">
      <el-breadcrumb-item v-for="(item, index) in levelList" :key="item.path">
        <span
          v-if="item.redirect === 'noRedirect' || index == levelList.length - 1"
          class="cursor-text text-[#97a8be]"
          >{{ item.meta.title }}</span
        >
        <a v-else @click.prevent="handleLink(item)">{{ item.meta.title }}</a>
      </el-breadcrumb-item>
    </transition-group>
  </el-breadcrumb>
</template>

<script setup>
import { nextTick } from 'vue'
import { useResizeObserver } from '@vueuse/core'

const route = useRoute()
const router = useRouter()
const levelList = ref([])
const breadcrumbRef = ref(null)

// 面包屑更新后把横向滚动定位到最右端：层级过多时默认露出当前页（最深一级）
// 滚动容器是 el-breadcrumb 根元素本身（navbar 给它的 .breadcrumb-container 设了 overflow-x:auto）
function scrollToEnd() {
  nextTick(() => {
    const scroller = breadcrumbRef.value?.$el
    if (scroller) scroller.scrollLeft = scroller.scrollWidth
  })
}

// 切换标签栏位置/窗口缩放/侧栏收展改变宽度但不触发路由更新，按容器尺寸变化重新定位到最深一级
// 容器宽度由 navbar 的 flex 决定，面包屑内容变化不会触发
useResizeObserver(breadcrumbRef, () => scrollToEnd())

function getBreadcrumb() {
  // only show routes with meta.title
  let matched = route.matched.filter((item) => item.meta && item.meta.title)
  const first = matched[0]
  // 判断是否为首页
  if (!isDashboard(first)) {
    matched = [{ path: '/admin/dashboard', meta: { title: '首页' } }].concat(matched)
  }

  levelList.value = matched.filter((item) => item.meta && item.meta.title && item.meta.breadcrumb !== false)
  scrollToEnd()
}
function isDashboard(route) {
  const name = route && route.name
  if (!name) {
    return false
  }
  return name.trim() === 'Dashboard'
}
function handleLink(item) {
  const { redirect, path } = item
  if (redirect) {
    router.push(redirect)
    return
  }
  router.push(path)
}

watchEffect(() => {
  // if you go to the redirect page, do not update the breadcrumbs
  if (route.path.startsWith('/admin/redirect/')) {
    return
  }
  getBreadcrumb()
})
getBreadcrumb()
</script>

<style lang="scss" scoped>
.app-breadcrumb.el-breadcrumb {
  display: flex;
  flex-wrap: nowrap;
  align-items: center;
  margin-left: var(--admin-navbar-item-padding);
  font-size: var(--admin-font-reference);
  line-height: var(--t-navbar-height);

  // el-breadcrumb__item 默认 float:left，窄屏会换行下沉；改 flex 横排不换行
  :deep(.el-breadcrumb__item) {
    flex-shrink: 0;
    float: none;
    display: inline-flex;
    align-items: center;
  }
}
</style>

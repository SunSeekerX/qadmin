<template>
  <div id="tags-view-container" ref="tagsViewContainer" class="tags-view-container" :class="{ 'is-inline': inline }">
    <scroll-pane ref="scrollPaneRef" class="tags-view-wrapper" @scroll="handleScroll">
      <router-link
        v-for="tag in visitedViews"
        :key="tag.path"
        :data-path="tag.path"
        :class="isActive(tag) ? 'active' : ''"
        :to="{ path: tag.path, query: tag.query, fullPath: tag.fullPath }"
        class="tags-view-item"
        @click.middle="!isAffix(tag) ? closeSelectedTag(tag) : ''"
        @contextmenu.prevent="openMenu(tag, $event)"
      >
        {{ tag.title }}
        <span v-if="!isAffix(tag)" @click.prevent.stop="closeSelectedTag(tag)">
          <close class="el-icon-close" style="width: 1em; height: 1em; vertical-align: middle" />
        </span>
      </router-link>
    </scroll-pane>
    <!-- Teleport 到 body 用 fixed 定位：内嵌 navbar 时 navbar 的 overflow:hidden 会裁掉容器内的绝对定位菜单 -->
    <Teleport to="body">
      <ul ref="contextMenuRef" v-show="visible" :style="{ left: left + 'px', top: top + 'px' }" class="contextmenu">
        <li @click="refreshSelectedTag(selectedTag)"> <refresh-right style="width: 1em; height: 1em" /> 刷新页面 </li>
        <li v-if="!isAffix(selectedTag)" @click="closeSelectedTag(selectedTag)">
          <close style="width: 1em; height: 1em" /> 关闭当前
        </li>
        <li @click="closeOthersTags"> <circle-close style="width: 1em; height: 1em" /> 关闭其他 </li>
        <li v-if="!isFirstView()" @click="closeLeftTags"> <back style="width: 1em; height: 1em" /> 关闭左侧 </li>
        <li v-if="!isLastView()" @click="closeRightTags"> <right style="width: 1em; height: 1em" /> 关闭右侧 </li>
        <li @click="closeAllTags(selectedTag)"> <circle-close style="width: 1em; height: 1em" /> 全部关闭 </li>
      </ul>
    </Teleport>
  </div>
</template>

<script setup>
import { useResizeObserver } from '@vueuse/core'

import { getNormalPath } from '@/admin/libs/utils.js'
import * as tab from '@/admin/libs/tab.js'
import useTagsViewStore from '@/admin/store/modules/tagsView.js'
import usePermissionStore from '@/admin/store/modules/permission.js'
import ScrollPane from './ScrollPane.vue'

// inline: 嵌在 navbar 面包屑右侧，否则为 navbar 下方独立一行
defineProps({
  inline: { type: Boolean, default: false },
})

const visible = ref(false)
const top = ref(0)
const left = ref(0)
const selectedTag = ref({})
const affixTags = ref([])
const scrollPaneRef = ref(null)
const tagsViewContainer = ref(null)
const contextMenuRef = ref(null)

const route = useRoute()
const router = useRouter()

const visitedViews = computed(() => useTagsViewStore().visitedViews)
const routes = computed(() => usePermissionStore().routes)

watch(route, () => {
  addTags()
  moveToCurrentTag()
})
// fixed 菜单不随页面滚动/缩放移动，发生时直接收起
watch(visible, (value) => {
  if (value) {
    document.body.addEventListener('click', closeMenu)
    window.addEventListener('resize', closeMenu)
    window.addEventListener('scroll', closeMenu)
  } else {
    document.body.removeEventListener('click', closeMenu)
    window.removeEventListener('resize', closeMenu)
    window.removeEventListener('scroll', closeMenu)
  }
})
// 切换位置/TopNav/跨 992px 会重建本组件(独立行与内嵌是两个实例)，挂载时按路由切换同一口径定位当前标签
onMounted(() => {
  initTags()
  addTags()
  moveToCurrentTag()
})
// 挂载后容器尺寸变化(侧栏收展/窗口缩放/右侧菜单宽度变化)可能把当前标签挤出视口；只做最小滚动，已可见时不动
// 容器宽度只由布局决定，增删标签不会触发
useResizeObserver(tagsViewContainer, () => moveToCurrentTag(false))
// 切换位置会在菜单打开时销毁本组件，watch 来不及走关闭分支
onUnmounted(() => {
  document.body.removeEventListener('click', closeMenu)
  window.removeEventListener('resize', closeMenu)
  window.removeEventListener('scroll', closeMenu)
})

function isActive(r) {
  return r.path === route.path
}
function isAffix(tag) {
  return tag.meta && tag.meta.affix
}
function isFirstView() {
  try {
    return selectedTag.value.fullPath === '/admin/dashboard' || selectedTag.value.fullPath === visitedViews.value[1].fullPath
  } catch (err) {
    return false
  }
}
function isLastView() {
  try {
    return selectedTag.value.fullPath === visitedViews.value[visitedViews.value.length - 1].fullPath
  } catch (err) {
    return false
  }
}
function filterAffixTags(routes, basePath = '') {
  let tags = []
  routes.forEach((route) => {
    if (route.meta && route.meta.affix) {
      const tagPath = getNormalPath(basePath + '/' + route.path)
      tags.push({
        fullPath: tagPath,
        path: tagPath,
        name: route.name,
        meta: { ...route.meta },
      })
    }
    if (route.children) {
      const tempTags = filterAffixTags(route.children, route.path)
      if (tempTags.length >= 1) {
        tags = [...tags, ...tempTags]
      }
    }
  })
  return tags
}
function initTags() {
  const res = filterAffixTags(routes.value)
  affixTags.value = res
  for (const tag of res) {
    // Must have tag name
    if (tag.name) {
      useTagsViewStore().addVisitedView(tag)
    }
  }
}
function addTags() {
  const { name } = route
  if (name) {
    useTagsViewStore().addView(route)
    if (route.meta.link) {
      useTagsViewStore().addIframeView(route)
    }
  }
  return false
}
function moveToCurrentTag(revealNeighbors = true) {
  nextTick(() => {
    for (const r of visitedViews.value) {
      if (r.path === route.path) {
        scrollPaneRef.value.moveToTarget(r, revealNeighbors)
        // when query is different then update
        if (r.fullPath !== route.fullPath) {
          useTagsViewStore().updateVisitedView(route)
        }
      }
    }
  })
}
function refreshSelectedTag(view) {
  tab.refreshPage(view)
  if (route.meta.link) {
    useTagsViewStore().delIframeView(route)
  }
}
function closeSelectedTag(view) {
  tab.closePage(view).then(({ visitedViews }) => {
    if (isActive(view)) {
      toLastView(visitedViews, view)
    }
  })
}
function closeRightTags() {
  tab.closeRightPage(selectedTag.value).then((visitedViews) => {
    if (!visitedViews.find((i) => i.fullPath === route.fullPath)) {
      toLastView(visitedViews)
    }
  })
}
function closeLeftTags() {
  tab.closeLeftPage(selectedTag.value).then((visitedViews) => {
    if (!visitedViews.find((i) => i.fullPath === route.fullPath)) {
      toLastView(visitedViews)
    }
  })
}
function closeOthersTags() {
  router.push(selectedTag.value).catch(() => {})
  tab.closeOtherPage(selectedTag.value).then(() => {
    moveToCurrentTag()
  })
}
function closeAllTags(view) {
  tab.closeAllPage().then(({ visitedViews }) => {
    if (affixTags.value.some((tag) => tag.path === route.path)) {
      return
    }
    toLastView(visitedViews, view)
  })
}
function toLastView(visitedViews, view) {
  const latestView = visitedViews.slice(-1)[0]
  if (latestView) {
    router.push(latestView.fullPath)
  } else {
    // now the default is to redirect to the home page if there is no tags-view,
    // you can adjust it according to your needs.
    if (view.name === 'Dashboard') {
      // to reload home page
      router.replace({ path: '/admin/redirect' + view.fullPath })
    } else {
      router.push('/admin/dashboard')
    }
  }
}
// 菜单为视口 fixed 定位：先按鼠标位置显示，渲染后按实际尺寸夹在视口内，避免贴右/贴底时被裁
async function openMenu(tag, e) {
  const anchorX = e.clientX + 12
  const anchorY = e.clientY
  left.value = anchorX
  top.value = anchorY
  selectedTag.value = tag
  visible.value = true
  await nextTick()
  if (!visible.value) return
  const { width, height } = contextMenuRef.value.getBoundingClientRect()
  left.value = Math.max(8, Math.min(anchorX, window.innerWidth - width - 8))
  top.value = Math.max(8, Math.min(anchorY, window.innerHeight - height - 8))
}
function closeMenu() {
  visible.value = false
}
function handleScroll() {
  closeMenu()
}
</script>

<style lang="scss" scoped>
.tags-view-container {
  width: 100%;
  height: var(--t-tagsview-height);
  border-bottom: 1px solid var(--t-border);
  background: var(--t-bg-surface);
  box-shadow: none;

  .tags-view-wrapper {
    .tags-view-item {
      display: inline-block;
      position: relative;
      height: var(--t-tag-height);
      margin-top: calc((var(--t-tagsview-height) - var(--t-tag-height)) / 2);
      margin-left: 3px;
      padding: 0 calc(var(--admin-navbar-item-padding) + 2px);
      border: none;
      border-radius: var(--t-tag-radius);
      background: transparent;
      color: var(--t-text-muted);
      font-size: var(--t-tag-font-size);
      line-height: var(--t-tag-height);
      cursor: pointer;
      transition: all var(--t-transition-fast) ease;

      &:first-of-type {
        margin-left: calc(var(--admin-navbar-item-padding) * 1.5);
      }

      &:last-of-type {
        margin-right: calc(var(--admin-navbar-item-padding) * 1.5);
      }

      &:hover {
        background: var(--t-bg-hover);
        color: var(--t-text-primary);
      }

      &.active {
        background-color: var(--t-color-primary);
        color: #fff;

        &::before {
          display: none;
        }
      }
    }
  }

  // 嵌入 navbar：去掉独立行的高度/底边/底色，占满面包屑与右侧菜单之间的剩余宽度，标签垂直居中
  // basis 与面包屑同为 320px(见 Navbar.vue .with-tags)，空间不足时两者等比收缩
  &.is-inline {
    flex: 1 1 320px;
    min-width: 0;
    height: 100%;
    border-bottom: none;
    background: transparent;

    // 比 ScrollPane 写死的 39px 多一级选择器，保证覆盖
    .tags-view-wrapper :deep(.el-scrollbar__wrap) {
      height: 100%;
    }

    .tags-view-wrapper .tags-view-item {
      margin-top: calc((var(--t-navbar-height) - var(--t-tag-height)) / 2);

      &:first-of-type {
        margin-left: 0;
      }
    }
  }
}

.contextmenu {
  position: fixed;
  z-index: 3000;
  width: max-content;
  max-width: calc(100vw - 16px);
  max-height: calc(100dvh - 16px);
  overflow: auto;
  margin: 0;
  padding: 4px;
  list-style-type: none;
  border: 1px solid var(--t-border);
  border-radius: var(--t-radius-md);
  background: var(--t-bg-surface);
  box-shadow: var(--t-shadow-md);
  color: var(--t-text-primary);
  font-size: var(--admin-font-reference, 14px);
  font-weight: 500;

  li {
    margin: 0;
    padding: 6px 12px;
    border-radius: var(--t-radius-sm);
    cursor: pointer;

    &:hover {
      background: var(--t-bg-hover);
    }
  }
}
</style>

<style lang="scss">
//reset element css of el-icon-close
.tags-view-wrapper {
  .tags-view-item {
    .el-icon-close {
      width: 16px;
      height: 16px;
      transform-origin: 100% 50%;
      transition: all 0.3s cubic-bezier(0.645, 0.045, 0.355, 1);
      border-radius: 50%;
      text-align: center;
      vertical-align: 2px;

      &::before {
        display: inline-block;
        transform: scale(0.6);
        vertical-align: -3px;
      }

      &:hover {
        width: 12px !important;
        height: 12px !important;
        background-color: var(--t-text-muted);
        color: #fff;
      }
    }
  }
}
</style>

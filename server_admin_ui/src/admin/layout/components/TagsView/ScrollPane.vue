<template>
  <el-scrollbar ref="scrollContainer" :vertical="false" class="scroll-container" @wheel.prevent="handleScroll">
    <slot />
  </el-scrollbar>
</template>

<script setup>
const tagAndTagSpacing = ref(4)
const { proxy } = getCurrentInstance()

const scrollWrapper = computed(() => proxy.$refs.scrollContainer.$refs.wrapRef)

onMounted(() => {
  scrollWrapper.value.addEventListener('scroll', emitScroll, true)
})
onBeforeUnmount(() => {
  scrollWrapper.value.removeEventListener('scroll', emitScroll)
})

function handleScroll(e) {
  const eventDelta = e.wheelDelta || -e.deltaY * 40
  const $scrollWrapper = scrollWrapper.value
  $scrollWrapper.scrollLeft = $scrollWrapper.scrollLeft + eventDelta / 4
}
const emits = defineEmits()
const emitScroll = () => {
  emits('scroll')
}

// revealNeighbors: 首尾标签贴边, 中间标签尽量露出左右邻居; 为 false 时只在当前标签不完整可见时最小滚动(容器尺寸变化用, 不打断手动滚动)
// 最终以当前标签完整可见为准: 容器窄到放不下邻居时邻居让位, 比容器还宽时对齐左边
// 标签按本容器 DOM 顺序取, 与 visitedViews 的 v-for 顺序一致
function moveToTarget(currentTag, revealNeighbors) {
  const $scrollWrapper = scrollWrapper.value
  const viewWidth = $scrollWrapper.clientWidth
  const tagElements = [...$scrollWrapper.querySelectorAll('.tags-view-item')]
  const currentIndex = tagElements.findIndex((element) => element.dataset.path === currentTag.path)
  const currentElement = tagElements[currentIndex]
  const prevElement = tagElements[currentIndex - 1]
  const nextElement = tagElements[currentIndex + 1]
  const leftEdge = (element) => element.offsetLeft - tagAndTagSpacing.value
  const rightEdge = (element) => element.offsetLeft + element.offsetWidth + tagAndTagSpacing.value

  let scrollLeft = $scrollWrapper.scrollLeft
  if (revealNeighbors) {
    if (!prevElement) scrollLeft = 0
    else if (!nextElement) scrollLeft = $scrollWrapper.scrollWidth - viewWidth
    else if (rightEdge(nextElement) > scrollLeft + viewWidth) scrollLeft = rightEdge(nextElement) - viewWidth
    else if (leftEdge(prevElement) < scrollLeft) scrollLeft = leftEdge(prevElement)
  }

  if (rightEdge(currentElement) > scrollLeft + viewWidth) scrollLeft = rightEdge(currentElement) - viewWidth
  if (leftEdge(currentElement) < scrollLeft) scrollLeft = leftEdge(currentElement)
  $scrollWrapper.scrollLeft = scrollLeft
}

defineExpose({
  moveToTarget,
})
</script>

<style lang="scss" scoped>
.scroll-container {
  position: relative;
  width: 100%;
  overflow: hidden;
  white-space: nowrap;

  :deep(.el-scrollbar__bar) {
    bottom: 0;
  }

  :deep(.el-scrollbar__wrap) {
    height: 39px;
  }
}
</style>

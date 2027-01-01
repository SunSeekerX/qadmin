<template>
  <el-dialog v-model="visible" title="选择图标" width="min(960px, 95vw)" append-to-body destroy-on-close class="dialog-tall">
    <el-input v-model="keyword" placeholder="搜索图标名称（当前分类内）" clearable class="mb-3" />
    <el-tabs v-model="activeSet" class="mb-2">
      <el-tab-pane
        v-for="set in ICON_SETS"
        :key="set.prefix"
        :label="set.loaded ? `${set.label} (${set.names.length})` : set.label"
        :name="set.prefix"
      />
    </el-tabs>
    <div ref="gridRef" class="flex min-h-0 flex-1 flex-wrap content-start overflow-auto">
      <div
        v-for="name in shownNames"
        :key="name"
        class="icon-cell flex h-[74px] w-[136px] cursor-pointer flex-col items-center justify-center gap-1 overflow-hidden rounded p-1 hover:bg-[var(--el-fill-color-light)]"
        :class="{ 'bg-[var(--el-fill-color)]': activeIcon === iconValue(name) }"
        :title="name"
        @click="select(name)"
      >
        <Icon v-if="currentSet.type === 'iconify'" class="text-[22px]" :icon="`${activeSet}:${name}`" />
        <svg-icon v-else :icon-class="name" style="width: 22px; height: 22px" />
        <span class="w-full line-clamp-2 break-all text-center text-sm leading-tight">{{ name }}</span>
      </div>
      <p v-if="currentSet.loading" class="w-full py-6 text-center text-sm text-[var(--el-text-color-secondary)]">
        正在加载图标集...
      </p>
      <p v-else-if="!filteredNames.length" class="w-full py-6 text-center text-sm text-[var(--el-text-color-secondary)]">
        无匹配图标
      </p>
    </div>
    <el-pagination
      v-if="filteredNames.length"
      v-model:current-page="currentPage"
      v-model:page-size="pageSize"
      :total="filteredNames.length"
      :page-sizes="[60, 120, 240, 480]"
      layout="total, sizes, prev, pager, next, jumper"
      class="my-1 justify-start"
      @current-change="scrollToTop"
      @size-change="onSizeChange"
    />
  </el-dialog>
</template>

<script setup>
import { Icon } from '@iconify/vue'

import { ensureIconSet, ICON_SETS } from './iconSets.js'

defineProps({
  activeIcon: { type: String, default: '' },
})
const emit = defineEmits(['selected'])

const PAGE = 120

const visible = ref(false)
const keyword = ref('')
const activeSet = ref(ICON_SETS[0].prefix)
const currentPage = ref(1)
const pageSize = ref(PAGE)
const gridRef = ref(null)

const currentSet = computed(() => ICON_SETS.find((set) => set.prefix === activeSet.value))
const filteredNames = computed(() => {
  const kw = keyword.value.trim().toLowerCase()
  return kw ? currentSet.value.names.filter((name) => name.includes(kw)) : currentSet.value.names
})
const shownNames = computed(() => {
  const start = (currentPage.value - 1) * pageSize.value
  return filteredNames.value.slice(start, start + pageSize.value)
})

// 切分类时按需懒加载对应图标集，并回到第一页滚回顶部
watch(activeSet, (prefix) => {
  if (visible.value) ensureIconSet(prefix)
})
watch([activeSet, keyword], () => {
  currentPage.value = 1
  scrollToTop()
})

const scrollToTop = () => {
  if (gridRef.value) gridRef.value.scrollTop = 0
}

// 切每页数量回第一页并滚回顶部, 避免按新 offset 跳段
const onSizeChange = () => {
  currentPage.value = 1
  scrollToTop()
}
// iconify 集合存 prefix:name; 本地 svg 存 svg:name 专用前缀, 防止纯名被 MenuIcon 的 ICON_MAP 误解析成 iconify 图标
const iconValue = (name) => (currentSet.value.type === 'svg' ? `svg:${name}` : `${activeSet.value}:${name}`)
const select = (name) => {
  emit('selected', iconValue(name))
  visible.value = false
}
const open = () => {
  keyword.value = ''
  activeSet.value = ICON_SETS[0].prefix
  currentPage.value = 1
  visible.value = true
  ensureIconSet(activeSet.value)
}

defineExpose({ open })
</script>

<style scoped>
.icon-cell {
  content-visibility: auto;
  contain-intrinsic-size: 136px 74px;
}
</style>

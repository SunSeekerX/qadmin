<template>
  <div :class="{ hidden: hidden }" class="pagination-container bg-[var(--admin-bg-surface)]">
    <el-pagination
      :background="background"
      v-model:current-page="currentPage"
      v-model:page-size="pageSize"
      :layout="layout"
      :page-sizes="effectivePageSizes"
      :pager-count="pagerCount"
      :total="total"
      @size-change="handleSizeChange"
      @current-change="handleCurrentChange"
    />
  </div>
</template>

<script setup>
import { scrollTo } from '@/admin/libs/scroll_to.js'
import * as pagePref from '@/admin/libs/page_pref.js'

const props = defineProps({
  total: {
    required: true,
    type: Number,
  },
  page: {
    type: Number,
    default: 1,
  },
  limit: {
    type: Number,
    default: 20,
  },
  // 不传则用系统配置的挡位列表（page_pref.pageSizes）
  pageSizes: {
    type: Array,
    default: null,
  },
  // 分页位置唯一 key，传了则切换挡位后按 key 记忆（页面初始化用 pagePref.initPageSize 取记忆值）
  storageKey: {
    type: String,
    default: null,
  },
  // 移动端页码按钮的数量端默认值5
  pagerCount: {
    type: Number,
    default: document.body.clientWidth < 992 ? 5 : 7,
  },
  layout: {
    type: String,
    default: 'total, sizes, prev, pager, next, jumper',
  },
  background: {
    type: Boolean,
    default: true,
  },
  autoScroll: {
    type: Boolean,
    default: true,
  },
  hidden: {
    type: Boolean,
    default: false,
  },
})

const emit = defineEmits()
const effectivePageSizes = computed(() => (props.pageSizes ? pagePref.normalizePageSizes(props.pageSizes) : pagePref.pageSizes))
const currentPage = computed({
  get() {
    return props.page
  },
  set(val) {
    emit('update:page', val)
  },
})
const pageSize = computed({
  get() {
    return props.limit
  },
  set(val) {
    emit('update:limit', val)
  },
})
watch(
  [() => props.limit, effectivePageSizes],
  ([limit, sizes]) => {
    if (!sizes.length) return
    const normalized = pagePref.resolveSupportedPageSize(limit, sizes, sizes[0])
    if (normalized !== limit) {
      pageSize.value = normalized
      if (props.storageKey) {
        pagePref.savePageSize(props.storageKey, normalized, sizes)
      }
    }
  },
  { immediate: true },
)
function handleSizeChange(val) {
  const normalized = pagePref.resolveSupportedPageSize(val, effectivePageSizes.value, effectivePageSizes.value[0])
  if (normalized !== val) {
    pageSize.value = normalized
  }
  if (props.storageKey) {
    pagePref.savePageSize(props.storageKey, normalized, effectivePageSizes.value)
  }
  if (currentPage.value * normalized > props.total) {
    currentPage.value = 1
  }
  emit('pagination', { page: currentPage.value, limit: normalized })
  if (props.autoScroll) {
    scrollTo(0, 800)
  }
}
function handleCurrentChange(val) {
  emit('pagination', { page: val, limit: pageSize.value })
  if (props.autoScroll) {
    scrollTo(0, 800)
  }
}
</script>

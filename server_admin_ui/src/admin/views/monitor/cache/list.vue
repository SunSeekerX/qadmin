<template>
  <div class="app-container flex flex-col gap-2 min-h-0" :class="isMobile ? 'h-auto' : 'md:h-full'">
    <AdminFilterBar :show-form="false">
      <template #quick>
        <span class="font-semibold text-[var(--el-text-color-primary)]">缓存列表</span>
        <AdminStatusDot v-if="nowCacheName" type="primary" :label="`当前前缀：${nowCacheName}`" />
      </template>
      <template #headerRight>
        <el-button icon="Refresh" :loading="loading" @click="refreshCacheNames">刷新缓存列表</el-button>
        <el-button icon="Refresh" :loading="subLoading" :disabled="!nowCacheName" @click="refreshCacheKeys">刷新键名</el-button>
        <el-popconfirm
          v-if="hasPermiOr(['monitor:cache:remove'])"
          title="确认清理全部缓存数据吗？"
          width="260"
          @confirm="handleClearCacheAll"
        >
          <template #reference>
            <el-button type="danger" plain icon="Delete">清理全部</el-button>
          </template>
        </el-popconfirm>
      </template>
    </AdminFilterBar>

    <div class="grid grid-cols-1 lg:grid-cols-3 gap-3 md:flex-1 md:min-h-0">
      <section class="flex flex-col min-h-0 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] overflow-hidden">
        <header class="shrink-0 flex items-center justify-between gap-2 px-3.5 py-2 border-0 border-b border-solid border-[var(--el-border-color-extra-light)] bg-[var(--el-fill-color-lighter)]">
          <div class="flex items-center gap-1.5 font-semibold text-[var(--el-text-color-primary)]">
            <Collection class="w-4 h-4 shrink-0" aria-hidden="true" />
            <span>缓存列表 ({{ cacheNames.length }})</span>
          </div>
          <el-button plain icon="Refresh" :loading="loading" @click="refreshCacheNames">刷新</el-button>
        </header>
        <div class="flex-1 min-h-0 p-2">
          <VirtualTable
            ref="nameTableRef"
            v-loading="loading"
            :data="cacheNames"
            :height="isMobile ? '45dvh' : '100%'"
            highlight-current-row
            class="cursor-pointer"
            @row-click="getCacheKeys"
          >
            <VirtualTableColumn label="#" width="48" type="index" align="center" />
            <VirtualTableColumn label="缓存名称 / 备注" prop="cacheName" min-width="160">
              <template #default="{ row }">
                <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
                  <CopyText :value="nameFormatter(row)" :copy-value="row.cacheName" class="font-mono font-medium text-[var(--el-text-color-primary)]" nowrap />
                  <span class="text-[var(--el-text-color-secondary)] truncate max-w-full">{{ row.remark || '-' }}</span>
                </div>
              </template>
            </VirtualTableColumn>
            <!-- 操作列纯 HTML button + 整格事件委托，机制见 libs/table_popper.js -->
            <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" width="78">
              <template #default="{ row }">
                <div class="table-action-row" @click.stop="onNameActionClick($event, row)">
                  <button v-if="hasPermiOr(['monitor:cache:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="clearName">
                    <el-icon><Delete /></el-icon><span>删除</span>
                  </button>
                </div>
              </template>
            </VirtualTableColumn>
          </VirtualTable>
        </div>
      </section>

      <section class="flex flex-col min-h-0 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] overflow-hidden">
        <header class="shrink-0 flex items-center justify-between gap-2 px-3.5 py-2 border-0 border-b border-solid border-[var(--el-border-color-extra-light)] bg-[var(--el-fill-color-lighter)]">
          <div class="flex items-center gap-1.5 font-semibold text-[var(--el-text-color-primary)]">
            <Key class="w-4 h-4 shrink-0" aria-hidden="true" />
            <span>键名列表 ({{ cacheKeys.length }})</span>
          </div>
          <el-button plain icon="Refresh" :loading="subLoading" :disabled="!nowCacheName" @click="refreshCacheKeys">刷新</el-button>
        </header>
        <div class="flex-1 min-h-0 p-2">
          <VirtualTable
            ref="keyTableRef"
            v-loading="subLoading"
            :data="cacheKeys"
            :height="isMobile ? '45dvh' : '100%'"
            highlight-current-row
            class="cursor-pointer"
            @row-click="handleCacheValue"
          >
            <VirtualTableColumn label="#" width="48" type="index" align="center" />
            <VirtualTableColumn label="缓存键名" min-width="170">
              <template #default="scope">
                <CopyText :value="keyFormatter(scope.row)" :copy-value="scope.row" class="font-mono" nowrap />
              </template>
            </VirtualTableColumn>
            <!-- 操作列纯 HTML button + 整格事件委托，机制见 libs/table_popper.js -->
            <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" width="78">
              <template #default="scope">
                <div class="table-action-row" @click.stop="onKeyActionClick($event, scope.row)">
                  <button v-if="hasPermiOr(['monitor:cache:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="clearKey">
                    <el-icon><Delete /></el-icon><span>删除</span>
                  </button>
                </div>
              </template>
            </VirtualTableColumn>
          </VirtualTable>
        </div>
      </section>

      <section class="flex flex-col min-h-0 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] overflow-hidden">
        <header class="shrink-0 flex items-center justify-between gap-2 px-3.5 py-2 border-0 border-b border-solid border-[var(--el-border-color-extra-light)] bg-[var(--el-fill-color-lighter)]">
          <div class="flex items-center gap-1.5 font-semibold text-[var(--el-text-color-primary)]">
            <Document class="w-4 h-4 shrink-0" aria-hidden="true" />
            <span>缓存内容</span>
          </div>
        </header>
        <div class="flex-1 min-h-0 overflow-auto p-3 flex flex-col gap-3">
          <AdminKvGrid title="缓存定位" :columns="1" :items="cacheMetaItems" />
          <AdminCodeViewer
            title="缓存内容"
            :value="cacheForm.cacheValue"
            placeholder="点击左侧键名查看缓存内容"
            default-tree
            max-height="calc(100dvh - 380px)"
          />
        </div>
      </section>
    </div>
  </div>
</template>

<script setup name="CacheList">
import { computed, ref } from 'vue'

import AdminCodeViewer from '@/admin/components/admin_code_viewer.vue'
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminKvGrid from '@/admin/components/admin_kv_grid.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as cache from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'

const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮的 class + 整格事件委托，尺寸档位从 appStore.size 派生。
const { btn } = useTablePopper(computed(() => appStore.size))

const onNameActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  if (actEl.dataset.act === 'clearName') void handleClearCacheName(row)
}

const onKeyActionClick = (event, cacheKey) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  if (actEl.dataset.act === 'clearKey') void handleClearCacheKey(cacheKey)
}

const cacheNames = ref([])
const cacheKeys = ref([])
const cacheForm = ref({})
const loading = ref(true)
const subLoading = ref(false)
const nowCacheName = ref('')
const nameTableRef = ref(null)
const keyTableRef = ref(null)

const cacheMetaItems = computed(() => [
  { label: '缓存名称', value: cacheForm.value.cacheName || '', placeholder: '未选择', valueClass: 'font-mono' },
  { label: '缓存键名', value: cacheForm.value.cacheKey || '', placeholder: '未选择', valueClass: 'font-mono' },
])

const getCacheNames = async () => {
  loading.value = true
  const response = await cache.listCacheName()
  loading.value = false
  if (!response) return
  cacheNames.value = response.data || []
}

const refreshCacheNames = () => {
  void getCacheNames()
  modal.msgSuccess('刷新缓存列表成功')
}

const handleClearCacheName = async (row) => {
  const res = await cache.clearCacheName(row.cacheName)
  if (!res) return
  modal.msgSuccess(`清理缓存名称[${row.cacheName}]成功`)
  void getCacheKeys()
}

const getCacheKeys = async (row) => {
  const cacheName = row !== undefined ? row.cacheName : nowCacheName.value
  if (cacheName === '') return
  subLoading.value = true
  const response = await cache.listCacheKey(cacheName)
  subLoading.value = false
  if (!response) return
  cacheKeys.value = response.data || []
  nowCacheName.value = cacheName
}

const refreshCacheKeys = () => {
  void getCacheKeys()
  modal.msgSuccess('刷新键名列表成功')
}

const handleClearCacheKey = async (cacheKey) => {
  const res = await cache.clearCacheKey(cacheKey)
  if (!res) return
  modal.msgSuccess(`清理缓存键名[${cacheKey}]成功`)
  void getCacheKeys()
}

const nameFormatter = (row) => String(row?.cacheName || '').replace(':', '')
const keyFormatter = (cacheKey) => String(cacheKey || '').replace(nowCacheName.value, '')

const handleCacheValue = async (cacheKey) => {
  const response = await cache.getCacheValue(nowCacheName.value, cacheKey)
  if (!response) return
  cacheForm.value = response.data || {}
}

const handleClearCacheAll = async () => {
  const res = await cache.clearCacheAll()
  if (!res) return
  modal.msgSuccess('清理全部缓存成功')
  cacheKeys.value = []
  cacheForm.value = {}
}

void getCacheNames()
</script>

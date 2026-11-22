<template>
  <div class="app-container">
    <el-row :gutter="10">
      <el-col :span="8" :xs="24">
        <el-card style="height: calc(100vh - 125px)">
          <template #header>
            <Collection style="width: 1em; height: 1em; vertical-align: middle" />
            <span style="vertical-align: middle">缓存列表</span>
            <el-button style="float: right" type="info" icon="Refresh" @click="refreshCacheNames()">刷新</el-button>
          </template>
          <VirtualTable
            ref="nameTableRef"
            v-loading="loading"
            :data="cacheNames"
            :max-height="nameTableMaxHeight"
            highlight-current-row
            @row-click="getCacheKeys"
            style="width: 100%"
          >
            <VirtualTableColumn label="序号" width="60" type="index"></VirtualTableColumn>

            <VirtualTableColumn
              label="缓存名称"
              align="center"
              prop="cacheName"
              :show-overflow-tooltip="true"
              :formatter="nameFormatter"
            ></VirtualTableColumn>

            <VirtualTableColumn label="备注" align="center" prop="remark" :show-overflow-tooltip="true" />
            <!-- 操作列纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
            <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" min-width="160">
              <template #default="scope">
                <div class="table-action-row" @click="onNameActionClick($event, scope.row)">
                  <button v-if="hasPermiOr(['monitor:cache:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="clearName"><el-icon><Delete /></el-icon><span>删除</span></button>
                </div>
              </template>
            </VirtualTableColumn>
          </VirtualTable>
        </el-card>
      </el-col>

      <el-col :span="8" :xs="24">
        <el-card style="height: calc(100vh - 125px)">
          <template #header>
            <Key style="width: 1em; height: 1em; vertical-align: middle" />
            <span style="vertical-align: middle">键名列表</span>
            <el-button style="float: right" type="info" icon="Refresh" @click="refreshCacheKeys()">刷新</el-button>
          </template>
          <VirtualTable
            ref="keyTableRef"
            v-loading="subLoading"
            :data="cacheKeys"
            :max-height="keyTableMaxHeight"
            highlight-current-row
            @row-click="handleCacheValue"
            style="width: 100%"
          >
            <VirtualTableColumn label="序号" width="60" type="index"></VirtualTableColumn>
            <VirtualTableColumn label="缓存键名" align="center" :show-overflow-tooltip="true" :formatter="keyFormatter">
            </VirtualTableColumn>
            <!-- 操作列纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
            <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" min-width="160">
              <template #default="scope">
                <div class="table-action-row" @click="onKeyActionClick($event, scope.row)">
                  <button v-if="hasPermiOr(['monitor:cache:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="clearKey"><el-icon><Delete /></el-icon><span>删除</span></button>
                </div>
              </template>
            </VirtualTableColumn>
          </VirtualTable>
        </el-card>
      </el-col>

      <el-col :span="8" :xs="24">
        <el-card :bordered="false" style="height: calc(100vh - 125px)">
          <template #header>
            <Document style="width: 1em; height: 1em; vertical-align: middle" />
            <span style="vertical-align: middle">缓存内容</span>
            <el-button style="float: right" type="danger" icon="Refresh" v-if="hasPermiOr(['monitor:cache:remove'])" @click="handleClearCacheAll()">清理全部</el-button>
          </template>
          <el-form :model="cacheForm">
            <el-row :gutter="32">
              <el-col :offset="1" :span="22" :xs="{ span: 24, offset: 0 }">
                <el-form-item label="缓存名称:" prop="cacheName">
                  <el-input v-model="cacheForm.cacheName" :readOnly="true" />
                </el-form-item>
              </el-col>
              <el-col :offset="1" :span="22" :xs="{ span: 24, offset: 0 }">
                <el-form-item label="缓存键名:" prop="cacheKey">
                  <el-input v-model="cacheForm.cacheKey" :readOnly="true" />
                </el-form-item>
              </el-col>
              <el-col :offset="1" :span="22" :xs="{ span: 24, offset: 0 }">
                <el-form-item label="缓存内容:" prop="cacheValue">
                  <el-input v-model="cacheForm.cacheValue" type="textarea" :rows="8" :readOnly="true" />
                </el-form-item>
              </el-col>
            </el-row>
          </el-form>
        </el-card>
      </el-col>
    </el-row>
  </div>
</template>

<script setup name="CacheList">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import * as cache from '@/admin/libs/http_api.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import * as modal from '@/admin/libs/modal.js'

const appStore = useAppStore()

// 纯 HTML 按钮的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
// 两张表无 tooltip / 二次确认（清理缓存原本就无二次确认），故不挂 TablePopperHost
const { btn } = useTablePopper(computed(() => appStore.size))

// 两张表各一套动作表：缓存名称表的行是对象、键名表的行是字符串
const onNameActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  if (actEl.dataset.act === 'clearName') handleClearCacheName(row)
}

const onKeyActionClick = (event, cacheKey) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  if (actEl.dataset.act === 'clearKey') handleClearCacheKey(cacheKey)
}

const cacheNames = ref([])
const cacheKeys = ref([])
const cacheForm = ref({})
const loading = ref(true)
const subLoading = ref(false)
const nowCacheName = ref('')
const nameTableRef = ref(null)
const keyTableRef = ref(null)
// 卡片固定高 calc(100vh - 125px)，底部预留 45px 贴齐卡身内边距
const nameTableMaxHeight = useTableMaxHeight(nameTableRef, 45)
const keyTableMaxHeight = useTableMaxHeight(keyTableRef, 45)

/** 查询缓存名称列表 */
const getCacheNames = async () => {
  loading.value = true
  const response = await cache.listCacheName()
  loading.value = false
  if (!response) return
  cacheNames.value = response.data
}

/** 刷新缓存名称列表 */
function refreshCacheNames() {
  getCacheNames()
  modal.msgSuccess('刷新缓存列表成功')
}

/** 清理指定名称缓存 */
const handleClearCacheName = async (row) => {
  const res = await cache.clearCacheName(row.cacheName)
  if (!res) return
  modal.msgSuccess('清理缓存名称[' + row.cacheName + ']成功')
  getCacheKeys()
}

/** 查询缓存键名列表 */
const getCacheKeys = async (row) => {
  const cacheName = row !== undefined ? row.cacheName : nowCacheName.value
  if (cacheName === '') {
    return
  }
  subLoading.value = true
  const response = await cache.listCacheKey(cacheName)
  subLoading.value = false
  if (!response) return
  cacheKeys.value = response.data
  nowCacheName.value = cacheName
}

/** 刷新缓存键名列表 */
function refreshCacheKeys() {
  getCacheKeys()
  modal.msgSuccess('刷新键名列表成功')
}

/** 清理指定键名缓存 */
const handleClearCacheKey = async (cacheKey) => {
  const res = await cache.clearCacheKey(cacheKey)
  if (!res) return
  modal.msgSuccess('清理缓存键名[' + cacheKey + ']成功')
  getCacheKeys()
}

/** 列表前缀去除 */
function nameFormatter(row) {
  return row.cacheName.replace(':', '')
}

/** 键名前缀去除 */
function keyFormatter(cacheKey) {
  return cacheKey.replace(nowCacheName.value, '')
}

/** 查询缓存内容详细 */
const handleCacheValue = async (cacheKey) => {
  const response = await cache.getCacheValue(nowCacheName.value, cacheKey)
  if (!response) return
  cacheForm.value = response.data
}

/** 清理全部缓存 */
const handleClearCacheAll = async () => {
  const res = await cache.clearCacheAll()
  if (!res) return
  modal.msgSuccess('清理全部缓存成功')
}

getCacheNames()
</script>

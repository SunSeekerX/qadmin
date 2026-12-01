<template>
  <div class="app-container relative flex flex-col gap-2 min-h-0" :class="isMobile ? 'h-auto' : 'md:h-full'">
    <TimeColumnProbe v-model="timeWidth" />

    <AdminFilterBar @submit="handleQuery">
      <el-input
        v-model="queryParams.userName"
        placeholder="用户名称"
        aria-label="用户名称"
        clearable
        class="!field-w-40"
        @clear="handleQuery"
      />
      <el-input
        v-model="queryParams.ipaddr"
        placeholder="登录地址 / IP"
        aria-label="登录地址"
        clearable
        class="!field-w-40"
        @clear="handleQuery"
      />

      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button @click="resetQuery">重置</el-button>
        <el-button icon="Refresh" :loading="loading" @click="getList">刷新</el-button>
      </template>
    </AdminFilterBar>

    <pagination
      v-show="total > 0"
      class="shrink-0"
      :total="total"
      v-model:page="pageNum"
      v-model:limit="pageSize"
      storage-key="monitor:online"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="onlineList.slice((pageNum - 1) * pageSize, pageNum * pageSize)"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="tokenId"
      >
        <VirtualTableColumn label="序号" width="52" type="index" align="center">
          <template #default="scope">
            <span class="tabular-nums">{{ (pageNum - 1) * pageSize + scope.$index + 1 }}</span>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="130" label="会话编号" prop="tokenId">
          <template #default="{ row }">
            <CopyText :value="row.tokenId" class="font-mono" nowrap />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="135" label="登录名称 / 部门" prop="userName">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
              <CopyText :value="row.userName" class="font-medium text-[var(--el-text-color-primary)]" nowrap />
              <CopyText :value="row.deptName" placeholder="未分配部门" class="text-[var(--el-text-color-secondary)]" nowrap />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="150" label="登录地址 / 地点" prop="ipaddr">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
              <CopyText :value="row.ipaddr" class="font-mono" nowrap />
              <CopyText :value="row.loginLocation" placeholder="未知地点" class="text-[var(--el-text-color-secondary)]" nowrap />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="135" label="浏览器 / 操作系统" prop="browser">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
              <CopyText :value="row.browser" nowrap />
              <CopyText :value="row.os" class="text-[var(--el-text-color-secondary)]" nowrap />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="登录 / 过期时间" :width="timeWidth + 40">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 py-0.5">
              <div class="flex items-center gap-1.5 w-max max-w-full whitespace-nowrap">
                <span class="w-8 shrink-0 text-[var(--el-text-color-secondary)]">登录</span>
                <CopyText :value="row.loginTime ? formatDateTime(row.loginTime) : ''" class="font-mono tabular-nums" nowrap />
              </div>
              <div class="flex items-center gap-1.5 w-max max-w-full whitespace-nowrap">
                <span class="w-8 shrink-0 text-[var(--el-text-color-secondary)]">过期</span>
                <CopyText :value="row.expireTime ? formatDateTime(row.expireTime) : ''" placeholder="-" class="font-mono tabular-nums" nowrap />
              </div>
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="剩余有效期" align="center" prop="expireSec" width="112">
          <template #default="{ row }">
            <AdminStatusDot :type="remainType(row.expireSec)" :label="formatRemain(row.expireSec)" />
          </template>
        </VirtualTableColumn>
        <!-- 操作列纯 HTML button + 整格事件委托，机制见 libs/table_popper.js -->
        <VirtualTableColumn
          width="92"
          label="操作"
          align="left"
          class-name="small-padding fixed-width table-action-cell"
          :fixed="isMobile ? false : 'right'"
        >
          <template #default="{ row }">
            <div class="table-action-row" @click="onActionClick($event, row)">
              <button
                v-if="hasPermiOr(['monitor:online:forceLogout'])"
                type="button"
                :class="btn({ plain: true, type: 'danger' })"
                data-act="forceLogout"
              >
                <el-icon><Delete /></el-icon><span>强退</span>
              </button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="Online">
import { computed, ref } from 'vue'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { forceLogout, listOnline as initData } from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const tableRef = ref(null)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')
const timeWidth = ref(230)

// 纯 HTML 按钮的 class + 整格事件委托，尺寸档位从 appStore.size 派生。
const { btn, openConfirm, resetTooltip, resetConfirm } = useTablePopper(computed(() => appStore.size))

const onlineList = ref([])
const loading = ref(true)
const total = ref(0)
const pageNum = ref(1)
const pageSize = ref(pagePref.initPageSize('monitor:online', 10))

const queryParams = ref({
  ipaddr: undefined,
  userName: undefined,
})

// 会话剩余有效期：-1=后端未设过期，0=即将失效
const formatRemain = (sec) => {
  if (sec === undefined || sec === null || sec < 0) return '永久'
  if (sec === 0) return '即将失效'
  const day = Math.floor(sec / 86400)
  const hour = Math.floor((sec % 86400) / 3600)
  const minute = Math.floor((sec % 3600) / 60)
  if (day > 0) return `${day}天${hour}小时`
  if (hour > 0) return `${hour}小时${minute}分`
  return `${minute}分`
}

const remainType = (sec) => {
  if (sec === undefined || sec === null || sec < 0) return 'info'
  if (sec <= 600) return 'danger'
  if (sec <= 3600) return 'warning'
  return 'success'
}

const getList = async () => {
  loading.value = true
  const response = await initData(queryParams.value)
  loading.value = false
  if (!response?.data) return
  resetTooltip()
  resetConfirm()
  onlineList.value = response.data.rows ?? []
  total.value = response.data.total ?? 0
}

const handleQuery = () => {
  pageNum.value = 1
  void getList()
}

const resetQuery = () => {
  queryParams.value.ipaddr = undefined
  queryParams.value.userName = undefined
  handleQuery()
}

const handleForceLogout = async (row) => {
  const res = await forceLogout(row.tokenId)
  if (!res) return
  void getList()
  modal.msgSuccess('删除成功')
}

const actionHandlers = {
  forceLogout: (row, el) => openConfirm(el, `是否确认强退名称为"${row.userName}"的用户?`, () => handleForceLogout(row), { width: 300 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

void getList()
</script>

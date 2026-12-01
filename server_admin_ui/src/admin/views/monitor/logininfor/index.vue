<template>
  <div class="app-container relative flex flex-col gap-2 min-h-0" :class="isMobile ? 'h-auto' : 'md:h-full'">
    <TimeColumnProbe v-model="timeWidth" />

    <AdminFilterBar
      :quick-options="statusQuickOptions"
      :quick-value="queryParams.status ?? ''"
      quick-label="状态"
      @quick-change="onStatusQuickChange"
      @submit="handleQuery"
    >
      <el-input
        v-model="queryParams.userName"
        placeholder="用户名称"
        aria-label="用户名称"
        clearable
        class="!field-w-36"
        @clear="handleQuery"
      />
      <el-input
        v-model="queryParams.ipaddr"
        placeholder="登录地址 / IP"
        aria-label="登录地址"
        clearable
        class="!field-w-36"
        @clear="handleQuery"
      />
      <el-date-picker
        v-model="dateRange"
        value-format="YYYY-MM-DD HH:mm:ss"
        type="daterange"
        range-separator="-"
        start-placeholder="开始日期"
        end-placeholder="结束日期"
        aria-label="登录时间"
        class="!grow-0 max-w-full"
        :default-time="[new Date(2000, 1, 1, 0, 0, 0), new Date(2000, 1, 1, 23, 59, 59)]"
        @change="handleQuery"
      />

      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button @click="resetQuery">重置</el-button>
        <el-button icon="Refresh" :loading="loading" @click="getList">刷新</el-button>
        <span
          v-if="hasPermiOr(['monitor:logininfor:export', 'monitor:logininfor:remove'])"
          class="h-4 w-px bg-[var(--el-border-color)] mx-0.5"
          aria-hidden="true"
        />
        <el-button
          v-if="hasPermiOr(['monitor:logininfor:export'])"
          type="warning"
          plain
          icon="Download"
          :loading="exportLoading"
          @click="handleExport"
        >导出</el-button>
        <el-popconfirm
          v-if="hasPermiOr(['monitor:logininfor:remove'])"
          title="是否确认清空所有登录日志数据项?"
          width="280"
          @confirm="handleClean"
        >
          <template #reference>
            <el-button type="danger" plain icon="Delete">清空</el-button>
          </template>
        </el-popconfirm>
      </template>
    </AdminFilterBar>

    <div
      v-if="hasPermiOr(['monitor:logininfor:remove'])"
      class="shrink-0 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 flex flex-wrap items-center gap-2 [&_.el-button+_.el-button]:!ml-0"
    >
      <span class="text-[var(--el-text-color-secondary)] tabular-nums">已选 {{ ids.length }} 项</span>
      <el-popconfirm
        :title="`是否确认删除访问编号为&quot;${ids}&quot;的数据项?`"
        width="320"
        @confirm="handleDelete()"
      >
        <template #reference>
          <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
        </template>
      </el-popconfirm>
    </div>

    <pagination
      v-show="total > 0"
      class="shrink-0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="monitor:logininfor"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="logininforRef"
        v-loading="loading"
        :data="logininforList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="infoId"
        :default-sort="defaultSort"
        @selection-change="handleSelectionChange"
        @sort-change="handleSortChange"
      >
        <VirtualTableColumn type="selection" width="48" align="center" />
        <VirtualTableColumn width="84" label="编号" align="center" prop="infoId">
          <template #default="{ row }">
            <CopyText :value="row.infoId" class="font-mono tabular-nums" nowrap />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn
          min-width="135"
          label="用户名称"
          prop="userName"
          sortable="custom"
          :sort-orders="['descending', 'ascending', null]"
        >
          <template #default="{ row }">
            <CopyText :value="row.userName" class="font-medium text-[var(--el-text-color-primary)]" nowrap />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="175" label="登录地点 / IP" prop="ipaddr">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
              <CopyText :value="row.ipaddr" class="font-mono" nowrap />
              <CopyText :value="row.loginLocation" placeholder="未知地点" class="text-[var(--el-text-color-secondary)]" nowrap />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="160" label="浏览器 / 操作系统" prop="browser">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
              <CopyText :value="row.browser" nowrap />
              <CopyText :value="row.os" class="text-[var(--el-text-color-secondary)]" nowrap />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn width="96" label="登录状态" align="center" prop="status">
          <template #default="{ row }">
            <AdminStatusDot :type="isStatusSuccess(row.status) ? 'success' : 'danger'" :label="statusLabel(row.status)" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="160" label="描述" prop="msg">
          <template #default="{ row }">
            <CopyText :value="row.msg" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn
          label="访问时间"
          align="center"
          prop="loginTime"
          sortable="custom"
          :sort-orders="['descending', 'ascending', null]"
          :width="timeWidth"
        >
          <template #default="{ row }">
            <CopyText :value="row.loginTime ? formatDateTime(row.loginTime) : ''" class="font-mono tabular-nums" nowrap />
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>
  </div>
</template>

<script setup name="Logininfor">
import { computed, getCurrentInstance, ref } from 'vue'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as logininfor from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()
const { sys_common_status } = proxy.useDict('sys_common_status')
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

const logininforRef = ref(null)
const timeWidth = ref(230)
const logininforList = ref([])
const loading = ref(true)
const exportLoading = ref(false)
const ids = ref([])
const multiple = ref(true)
const total = ref(0)
const dateRange = ref([])
const defaultSort = ref({ prop: 'loginTime', order: 'descending' })

const queryParams = ref({
  pageNum: 1,
  pageSize: pagePref.initPageSize('monitor:logininfor', 10),
  ipaddr: undefined,
  userName: undefined,
  status: undefined,
  orderByColumn: undefined,
  isAsc: undefined,
})

const isStatusSuccess = (value) => String(value) === '0'
const statusLabel = (value) => {
  const label = proxy.selectDictLabel(sys_common_status.value, value)
  if (label && label !== String(value)) return label
  return isStatusSuccess(value) ? '成功' : '失败'
}

const statusQuickOptions = computed(() => [
  { label: '全部状态', value: '' },
  ...(sys_common_status.value || []).map((dict) => ({
    label: dict.label,
    value: dict.value,
    dot: String(dict.value) === '0' ? 'success' : String(dict.value) === '1' ? 'danger' : 'info',
  })),
])

const getList = async () => {
  loading.value = true
  const response = await logininfor.listLogininfor(proxy.addDateRange(queryParams.value, dateRange.value))
  loading.value = false
  if (!response?.data) return
  logininforList.value = response.data.rows ?? []
  total.value = response.data.total ?? 0
}

const handleQuery = () => {
  queryParams.value.pageNum = 1
  void getList()
}

const onStatusQuickChange = (value) => {
  queryParams.value.status = value === '' ? undefined : value
  handleQuery()
}

const resetQuery = () => {
  dateRange.value = []
  queryParams.value.ipaddr = undefined
  queryParams.value.userName = undefined
  queryParams.value.status = undefined
  queryParams.value.pageNum = 1
  logininforRef.value?.sort(defaultSort.value.prop, defaultSort.value.order)
}

const handleSelectionChange = (selection) => {
  ids.value = selection.map((item) => item.infoId)
  multiple.value = !selection.length
}

const handleSortChange = ({ prop, order }) => {
  queryParams.value.orderByColumn = order ? prop : undefined
  queryParams.value.isAsc = order || undefined
  queryParams.value.pageNum = 1
  return getList()
}

// 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
const handleDelete = async (row) => {
  const res = await logininfor.delLogininfor(row?.infoId ?? ids.value)
  if (!res) return
  void getList()
  modal.msgSuccess('删除成功')
}

const handleClean = async () => {
  const res = await logininfor.cleanLogininfor()
  if (!res) return
  void getList()
  modal.msgSuccess('清空成功')
}

const handleExport = () => {
  exportLoading.value = true
  proxy
    .download(
      'monitor/logininfor/export',
      {
        ...queryParams.value,
      },
      `config_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}

void getList()
</script>

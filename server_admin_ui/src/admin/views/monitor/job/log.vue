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
        v-model="queryParams.jobName"
        placeholder="任务名称"
        aria-label="任务名称"
        clearable
        class="!field-w-36"
        @clear="handleQuery"
      />
      <el-select
        v-model="queryParams.jobGroup"
        filterable
        clearable
        placeholder="任务组名"
        aria-label="任务组名"
        class="!field-w-36"
        @change="handleQuery"
      >
        <el-option v-for="dict in sys_job_group" :key="dict.value" :label="dict.label" :value="dict.value" />
      </el-select>
      <el-date-picker
        v-model="dateRange"
        value-format="YYYY-MM-DD HH:mm:ss"
        type="daterange"
        range-separator="-"
        start-placeholder="开始日期"
        end-placeholder="结束日期"
        aria-label="执行时间"
        class="!grow-0 max-w-full"
        :default-time="[new Date(2000, 1, 1, 0, 0, 0), new Date(2000, 1, 1, 23, 59, 59)]"
        @change="handleQuery"
      />

      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button @click="resetQuery">重置</el-button>
        <el-button icon="Refresh" :loading="loading" @click="getList">刷新</el-button>
        <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
        <el-button
          v-if="hasPermiOr(['monitor:job:export'])"
          type="warning"
          plain
          icon="Download"
          :loading="exportLoading"
          @click="handleExport"
        >导出</el-button>
        <el-popconfirm
          v-if="hasPermiOr(['monitor:job:remove'])"
          title="是否确认清空所有调度日志数据项?"
          width="280"
          @confirm="handleClean"
        >
          <template #reference>
            <el-button type="danger" plain icon="Delete">清空</el-button>
          </template>
        </el-popconfirm>
        <el-button plain icon="Close" @click="handleClose">关闭</el-button>
      </template>
    </AdminFilterBar>

    <div
      v-if="hasPermiOr(['monitor:job:remove'])"
      class="shrink-0 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 flex flex-wrap items-center gap-2 [&_.el-button+_.el-button]:!ml-0"
    >
      <span class="text-[var(--el-text-color-secondary)] tabular-nums">已选 {{ ids.length }} 项</span>
      <el-popconfirm
        :title="`是否确认删除调度日志编号为&quot;${ids}&quot;的数据项?`"
        width="320"
        @confirm="handleDelete"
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
      storage-key="monitor:job_log"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="jobLogList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="jobLogId"
        @selection-change="handleSelectionChange"
      >
        <VirtualTableColumn type="selection" width="48" align="center" />
        <VirtualTableColumn label="编号" width="84" align="center" prop="jobLogId">
          <template #default="{ row }">
            <CopyText :value="row.jobLogId" class="font-mono tabular-nums" nowrap />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="175" label="任务名称 / 任务组" prop="jobName">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
              <CopyText :value="row.jobName" class="font-medium text-[var(--el-text-color-primary)]" nowrap />
              <dict-tag :options="sys_job_group" :value="row.jobGroup" />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="185" label="调用目标" prop="invokeTarget">
          <template #default="{ row }">
            <CopyText :value="row.invokeTarget" class="font-mono" nowrap />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="195" label="日志信息" prop="jobMessage">
          <template #default="{ row }">
            <CopyText :value="row.jobMessage" nowrap />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn width="92" label="执行状态" align="center" prop="status">
          <template #default="{ row }">
            <AdminStatusDot :type="isStatusSuccess(row.status) ? 'success' : 'danger'" :label="statusLabel(row.status)" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="执行时间" align="center" prop="createTime" :width="timeWidth">
          <template #default="{ row }">
            <CopyText :value="row.createTime ? formatDateTime(row.createTime) : ''" class="font-mono tabular-nums" nowrap />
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
                v-if="hasPermiOr(['monitor:job:query'])"
                type="button"
                :class="btn({ plain: true, type: 'info' })"
                data-act="view"
              >
                <el-icon><View /></el-icon><span>详细</span>
              </button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <AdminDetailDrawer
      :model-value="open"
      title="调度日志详情"
      :subtitle="form.jobLogId !== undefined ? `#${form.jobLogId} · ${form.jobName || '未命名任务'} · ${formatDateTime(form.createTime)}` : ''"
      :mono-subtitle="false"
      size="760px"
      :items="jobLogList"
      :current-item="form"
      row-key="jobLogId"
      @update:model-value="onDrawerVisibleChange"
      @navigate="onDrawerNavigate"
    >
      <template v-if="form.jobLogId !== undefined" #badge>
        <AdminStatusDot :type="isStatusSuccess(form.status) ? 'success' : 'danger'" :label="statusLabel(form.status)" />
      </template>

      <template v-if="form.jobLogId !== undefined">
        <AdminKvGrid title="调度信息" :items="detailItems" />
        <AdminCodeViewer title="日志信息" :value="form.jobMessage" placeholder="无日志信息" max-height="260px" />
        <AdminCodeViewer
          v-if="!isStatusSuccess(form.status) || form.exceptionInfo"
          title="异常堆栈 / 信息"
          :value="form.exceptionInfo"
          placeholder="无异常信息"
          max-height="380px"
        />
      </template>

      <template #footer-left>
        <el-button v-if="form.jobLogId !== undefined" plain icon="CopyDocument" @click="copyDetail">复制完整 JSON</el-button>
      </template>
      <template #footer>
        <el-button @click="open = false">关闭</el-button>
      </template>
    </AdminDetailDrawer>
  </div>
</template>

<script setup name="JobLog">
import { computed, getCurrentInstance, reactive, ref, toRefs } from 'vue'
import { useRoute } from 'vue-router'

import AdminCodeViewer from '@/admin/components/admin_code_viewer.vue'
import AdminDetailDrawer from '@/admin/components/admin_detail_drawer.vue'
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminKvGrid from '@/admin/components/admin_kv_grid.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as httpApi from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import * as tab from '@/admin/libs/tab.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()
const { sys_common_status, sys_job_group } = proxy.useDict('sys_common_status', 'sys_job_group')

const tableRef = ref(null)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')
const timeWidth = ref(230)
const route = useRoute()

// 纯 HTML 按钮的 class + 整格事件委托，尺寸档位从 appStore.size 派生。
const { btn } = useTablePopper(computed(() => appStore.size))

const jobLogList = ref([])
const open = ref(false)
const loading = ref(true)
const exportLoading = ref(false)
const ids = ref([])
const multiple = ref(true)
const total = ref(0)
const dateRange = ref([])

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('monitor:job_log', 10),
    jobName: undefined,
    jobGroup: undefined,
    status: undefined,
  },
})

const { queryParams, form } = toRefs(data)

const isStatusSuccess = (value) => String(value) === '0'
const jobGroupLabel = (value) => proxy.selectDictLabel(sys_job_group.value, value) || value
const statusLabel = (value) => {
  const label = proxy.selectDictLabel(sys_common_status.value, value)
  if (label && label !== String(value)) return label
  return isStatusSuccess(value) ? '正常' : '失败'
}

const statusQuickOptions = computed(() => [
  { label: '全部状态', value: '' },
  ...(sys_common_status.value || []).map((dict) => ({
    label: dict.label,
    value: dict.value,
    dot: String(dict.value) === '0' ? 'success' : String(dict.value) === '1' ? 'danger' : 'info',
  })),
])

const detailItems = computed(() => {
  const row = form.value
  if (row.jobLogId === undefined) return []
  return [
    { label: '日志编号', value: row.jobLogId, valueClass: 'font-mono tabular-nums' },
    { label: '执行状态', value: statusLabel(row.status), dot: true, tagType: isStatusSuccess(row.status) ? 'success' : 'danger' },
    { label: '任务名称', value: row.jobName },
    { label: '任务分组', value: jobGroupLabel(row.jobGroup) },
    { label: '执行时间', value: row.createTime ? formatDateTime(row.createTime) : '', valueClass: 'font-mono tabular-nums', nowrap: true, span: 2 },
    { label: '调用目标', value: row.invokeTarget, valueClass: 'font-mono', span: 2 },
  ]
})

const getList = async () => {
  loading.value = true
  const response = await httpApi.listJobLog(proxy.addDateRange(queryParams.value, dateRange.value))
  loading.value = false
  if (!response?.data) return
  jobLogList.value = response.data.rows ?? []
  total.value = response.data.total ?? 0
}

const handleClose = () => {
  tab.closeOpenPage({ path: '/admin/monitor/job' })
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
  queryParams.value.jobName = undefined
  queryParams.value.jobGroup = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleSelectionChange = (selection) => {
  ids.value = selection.map((item) => item.jobLogId)
  multiple.value = !selection.length
}

const handleView = (row) => {
  form.value = row
  open.value = true
}

const onDrawerVisibleChange = (visible) => {
  open.value = visible
  if (!visible) form.value = {}
}

const onDrawerNavigate = (row) => {
  form.value = row
}

const copyDetail = () => modal.copyToClipboard(JSON.stringify(form.value, null, 2), { silent: true })

const actionHandlers = {
  view: (row) => handleView(row),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const handleDelete = async () => {
  const res = await httpApi.delJobLog(ids.value)
  if (!res) return
  void getList()
  modal.msgSuccess('删除成功')
}

const handleClean = async () => {
  const res = await httpApi.cleanJobLog()
  if (!res) return
  void getList()
  modal.msgSuccess('清空成功')
}

const handleExport = () => {
  exportLoading.value = true
  proxy
    .download(
      'monitor/jobLog/export',
      {
        ...queryParams.value,
      },
      `job_log_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}

;(async () => {
  const jobId = route.params?.jobId
  if (jobId !== undefined && Number(jobId) !== 0) {
    const response = await httpApi.getJob(jobId)
    if (response?.data) {
      queryParams.value.jobName = response.data.jobName
      queryParams.value.jobGroup = response.data.jobGroup
    }
  }
  await getList()
})()
</script>

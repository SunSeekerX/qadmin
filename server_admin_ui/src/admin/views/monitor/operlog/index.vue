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
        v-model="queryParams.title"
        placeholder="系统模块"
        aria-label="系统模块"
        clearable
        class="!field-w-36"
        @clear="handleQuery"
      />
      <el-input
        v-model="queryParams.operName"
        placeholder="操作人员"
        aria-label="操作人员"
        clearable
        class="!field-w-32"
        @clear="handleQuery"
      />
      <el-select
        v-model="queryParams.businessType"
        filterable
        clearable
        placeholder="操作类型"
        aria-label="操作类型"
        class="!field-w-32"
        @change="handleQuery"
      >
        <el-option v-for="dict in sys_oper_type" :key="dict.value" :label="dict.label" :value="dict.value" />
      </el-select>
      <el-date-picker
        v-model="dateRange"
        value-format="YYYY-MM-DD HH:mm:ss"
        type="daterange"
        range-separator="-"
        start-placeholder="开始日期"
        end-placeholder="结束日期"
        aria-label="操作时间"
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
          v-if="hasPermiOr(['monitor:operlog:export'])"
          type="warning"
          plain
          icon="Download"
          :loading="exportLoading"
          @click="handleExport"
        >导出</el-button>
        <el-popconfirm
          v-if="hasPermiOr(['monitor:operlog:remove'])"
          title="是否确认清空所有操作日志数据项?"
          width="280"
          @confirm="handleClean"
        >
          <template #reference>
            <el-button type="danger" plain icon="Delete">清空</el-button>
          </template>
        </el-popconfirm>
        <ColumnSetting v-model="visibleColumns" :columns="COLUMN_DEFS" storage-key="monitor:operlog_v2" />
      </template>
    </AdminFilterBar>

    <div
      v-if="hasPermiOr(['monitor:operlog:remove'])"
      class="shrink-0 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 flex flex-wrap items-center gap-2 [&_.el-button+_.el-button]:!ml-0"
    >
      <span class="text-[var(--el-text-color-secondary)] tabular-nums">已选 {{ ids.length }} 项</span>
      <el-popconfirm
        :title="`是否确认删除日志编号为&quot;${ids}&quot;的数据项?`"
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
      storage-key="monitor:operlog"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="operlogRef"
        v-loading="loading"
        :data="operlogList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="operId"
        :default-sort="defaultSort"
        @selection-change="handleSelectionChange"
        @sort-change="handleSortChange"
      >
        <VirtualTableColumn type="selection" width="48" align="center" />
        <VirtualTableColumn v-if="showCol('operId')" width="80" label="编号" align="center" prop="operId">
          <template #default="{ row }">
            <CopyText :value="row.operId" class="font-mono tabular-nums" nowrap />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn v-if="showCol('module')" min-width="145" label="操作模块 / 类型" prop="title">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
              <CopyText :value="row.title" class="font-medium text-[var(--el-text-color-primary)]" nowrap />
              <dict-tag :options="sys_oper_type" :value="row.businessType" />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn v-if="showCol('request')" min-width="180" label="请求方式 / 地址" prop="operUrl">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
              <div class="flex items-center gap-1.5 min-w-0 max-w-full">
                <span
                  v-if="row.requestMethod"
                  :class="tag({ type: methodTagType(row.requestMethod), effect: 'plain' })"
                  class="shrink-0 font-mono"
                >{{ row.requestMethod }}</span>
                <CopyText :value="row.operUrl" class="font-mono min-w-0" nowrap />
              </div>
              <CopyText v-if="row.method" :value="row.method" class="font-mono text-[var(--el-text-color-secondary)] max-w-full" nowrap />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn
          v-if="showCol('operator')"
          label="操作人员 / IP / 地点"
          min-width="165"
          prop="operName"
          sortable="custom"
          :sort-orders="['descending', 'ascending', null]"
        >
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
              <CopyText :value="row.operName" class="font-medium text-[var(--el-text-color-primary)]" nowrap />
              <div class="flex items-center gap-1.5 min-w-0 max-w-full text-[var(--el-text-color-secondary)]">
                <CopyText :value="row.operIp" class="font-mono shrink-0" nowrap />
                <CopyText v-if="row.operLocation" :value="row.operLocation" class="min-w-0" nowrap />
              </div>
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn v-if="showCol('status')" width="88" label="状态" align="center" prop="status">
          <template #default="{ row }">
            <AdminStatusDot :type="isStatusSuccess(row.status) ? 'success' : 'danger'" :label="statusLabel(row.status)" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn
          v-if="showCol('costTime')"
          semantic="duration"
          label="消耗时间"
          align="right"
          prop="costTime"
          width="100"
          sortable="custom"
          :sort-orders="['descending', 'ascending', null]"
        >
          <template #default="{ row }">
            <span class="tabular-nums whitespace-nowrap">{{ row.costTime }}毫秒</span>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn
          v-if="showCol('operTime')"
          label="操作时间"
          align="center"
          prop="operTime"
          :width="timeWidth"
          sortable="custom"
          :sort-orders="['descending', 'ascending', null]"
        >
          <template #default="{ row }">
            <CopyText :value="row.operTime ? formatDateTime(row.operTime) : ''" class="font-mono tabular-nums" nowrap />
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
                v-if="hasPermiOr(['monitor:operlog:query'])"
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
      title="操作日志详情"
      :subtitle="form.operId !== undefined ? `#${form.operId} · ${form.title || '未命名模块'} · ${formatDateTime(form.operTime)}` : ''"
      :mono-subtitle="false"
      size="780px"
      :items="operlogList"
      :current-item="form"
      row-key="operId"
      @update:model-value="onDrawerVisibleChange"
      @navigate="onDrawerNavigate"
    >
      <template v-if="form.operId !== undefined" #badge>
        <AdminStatusDot :type="isStatusSuccess(form.status) ? 'success' : 'danger'" :label="statusLabel(form.status)" />
        <el-tag v-if="form.requestMethod" :type="methodTagType(form.requestMethod)" effect="plain" class="font-mono">{{ form.requestMethod }}</el-tag>
      </template>

      <template v-if="form.operId !== undefined">
        <AdminKvGrid title="请求与操作信息" :items="detailItems" />
        <AdminCodeViewer
          v-if="!isStatusSuccess(form.status) || form.errorMsg"
          title="异常信息"
          :value="form.errorMsg"
          placeholder="无异常信息"
          max-height="260px"
        />
        <AdminCodeViewer title="请求参数" :value="form.operParam" placeholder="无请求参数" default-tree max-height="320px" />
        <AdminCodeViewer title="返回结果" :value="form.jsonResult" placeholder="无返回结果" default-tree max-height="320px" />
      </template>

      <template #footer-left>
        <el-button v-if="form.operId !== undefined" plain icon="CopyDocument" @click="copyDetail">复制完整 JSON</el-button>
      </template>
      <template #footer>
        <el-button @click="open = false">关闭</el-button>
      </template>
    </AdminDetailDrawer>
  </div>
</template>

<script setup name="Operlog">
import { computed, getCurrentInstance, reactive, ref, toRefs } from 'vue'

import AdminCodeViewer from '@/admin/components/admin_code_viewer.vue'
import AdminDetailDrawer from '@/admin/components/admin_detail_drawer.vue'
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminKvGrid from '@/admin/components/admin_kv_grid.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import ColumnSetting from '@/admin/components/ColumnSetting/index.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { cleanOperlog, delOperlog, listOperlog as list } from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()
const { sys_oper_type, sys_common_status } = proxy.useDict('sys_oper_type', 'sys_common_status')
const operlogRef = ref(null)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')
const timeWidth = ref(230)

// 纯 HTML 按钮与标签的 class + 整格事件委托，尺寸档位从 appStore.size 派生。
const { btn, tag } = useTablePopper(computed(() => appStore.size))

const COLUMN_DEFS = [
  { key: 'operId', label: '日志编号' },
  { key: 'module', label: '操作模块 / 类型' },
  { key: 'request', label: '请求方式 / 地址' },
  { key: 'operator', label: '操作人员 / IP / 地点' },
  { key: 'status', label: '操作状态' },
  { key: 'costTime', label: '消耗时间' },
  { key: 'operTime', label: '操作时间' },
]
const visibleColumns = ref(COLUMN_DEFS.map((column) => column.key))
const showCol = (key) => visibleColumns.value.includes(key)

const operlogList = ref([])
const open = ref(false)
const loading = ref(true)
const exportLoading = ref(false)
const ids = ref([])
const multiple = ref(true)
const total = ref(0)
const dateRange = ref([])
const defaultSort = ref({ prop: 'operTime', order: 'descending' })

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('monitor:operlog', 10),
    title: undefined,
    operName: undefined,
    businessType: undefined,
    status: undefined,
    orderByColumn: undefined,
    isAsc: undefined,
  },
})

const { queryParams, form } = toRefs(data)

const isStatusSuccess = (value) => String(value) === '0'
const typeFormat = (row) => proxy.selectDictLabel(sys_oper_type.value, row.businessType)
const statusLabel = (value) => {
  const label = proxy.selectDictLabel(sys_common_status.value, value)
  if (label && label !== String(value)) return label
  return isStatusSuccess(value) ? '正常' : '失败'
}
const methodTagType = (method) => ({ GET: 'info', POST: 'primary', PUT: 'warning', PATCH: 'warning', DELETE: 'danger' })[String(method || '').toUpperCase()] ?? 'info'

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
  if (row.operId === undefined) return []
  return [
    { label: '日志编号', value: row.operId, valueClass: 'font-mono tabular-nums' },
    { label: '操作状态', value: statusLabel(row.status), dot: true, tagType: isStatusSuccess(row.status) ? 'success' : 'danger' },
    { label: '操作模块', value: row.title },
    { label: '操作类型', value: typeFormat(row) },
    { label: '请求方式', value: row.requestMethod, tag: Boolean(row.requestMethod), tagType: methodTagType(row.requestMethod), valueClass: 'font-mono' },
    { label: '消耗时间', value: `${row.costTime ?? 0} 毫秒`, valueClass: 'font-mono tabular-nums' },
    { label: '请求地址', value: row.operUrl, valueClass: 'font-mono', span: 2 },
    { label: '操作方法', value: row.method, valueClass: 'font-mono', span: 2 },
    { label: '操作人员', value: row.operName },
    { label: '操作时间', value: row.operTime ? formatDateTime(row.operTime) : '', valueClass: 'font-mono tabular-nums', nowrap: true },
    { label: '主机 IP', value: row.operIp, valueClass: 'font-mono' },
    { label: '操作地点', value: row.operLocation },
  ]
})

const getList = async () => {
  loading.value = true
  const response = await list(proxy.addDateRange(queryParams.value, dateRange.value))
  loading.value = false
  if (!response?.data) return
  operlogList.value = response.data.rows ?? []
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
  queryParams.value.title = undefined
  queryParams.value.operName = undefined
  queryParams.value.businessType = undefined
  queryParams.value.status = undefined
  queryParams.value.pageNum = 1
  operlogRef.value?.sort(defaultSort.value.prop, defaultSort.value.order)
}

const handleSelectionChange = (selection) => {
  ids.value = selection.map((item) => item.operId)
  multiple.value = !selection.length
}

const handleSortChange = ({ prop, order }) => {
  queryParams.value.orderByColumn = order ? prop : undefined
  queryParams.value.isAsc = order || undefined
  queryParams.value.pageNum = 1
  return getList()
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

// 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
const handleDelete = async (row) => {
  const res = await delOperlog(row?.operId ?? ids.value)
  if (!res) return
  void getList()
  modal.msgSuccess('删除成功')
}

const handleClean = async () => {
  const res = await cleanOperlog()
  if (!res) return
  void getList()
  modal.msgSuccess('清空成功')
}

const handleExport = () => {
  exportLoading.value = true
  proxy
    .download(
      'monitor/operlog/export',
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

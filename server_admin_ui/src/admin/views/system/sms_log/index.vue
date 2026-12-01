<template>
  <div class="app-container relative flex flex-col gap-2 md:h-[calc(100dvh_-_var(--admin-header-height))] md:min-h-0">
    <TimeColumnProbe v-model="timeColumnWidth" />

    <AdminFilterBar
      :quick-options="statusQuickOptions"
      :quick-value="queryParams.sendStatus || ''"
      quick-label="发送状态"
      :disabled="loading"
      @quick-change="onStatusQuickChange"
      @submit="handleQuery"
    >
      <el-input
        v-model="queryParams.mobile"
        placeholder="手机号"
        aria-label="手机号"
        clearable
        class="!w-[176px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="getList">刷新</el-button>
      </template>
    </AdminFilterBar>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:sms_log"
      :auto-scroll="false"
      class="shrink-0"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="logList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="id"
      >
        <VirtualTableColumn label="编号" align="center" prop="id" width="76">
          <template #default="{ row }">
            <CopyText :value="row.id" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="手机号 / 模板" prop="mobile" min-width="190">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 py-0.5 min-w-0">
              <CopyText :value="row.mobile" class="font-mono tabular-nums font-medium text-[var(--el-text-color-primary)]" />
              <div class="flex flex-wrap items-center gap-x-2 text-[var(--el-text-color-secondary)]">
                <CopyText :value="row.templateCode" placeholder="无模板编码" class="font-mono" />
                <span v-if="row.channelId" class="font-mono tabular-nums">渠道 #{{ row.channelId }}</span>
              </div>
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="短信内容 / 失败原因" prop="content" min-width="255">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 py-0.5 min-w-0">
              <div class="line-clamp-2 text-[var(--el-text-color-primary)]">
                <CopyText :value="row.content" />
              </div>
              <div v-if="row.errorMsg" class="line-clamp-2 text-[var(--el-color-danger)]">
                <CopyText :value="row.errorMsg" />
              </div>
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" align="center" width="92">
          <template #default="{ row }">
            <AdminStatusDot :type="statusTag(row.sendStatus)" :label="statusLabel(row.sendStatus)" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="发送时间" prop="createTime" :width="timeColumnWidth" class-name="audit-date-time">
          <template #default="{ row }">
            <CopyText :value="row.createTime ? formatDateTime(row.createTime) : ''" :copy-value="row.createTime" nowrap class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" width="92">
          <template #default="{ row }">
            <div class="table-action-row">
              <button type="button" :class="btn({ plain: true, type: 'primary' })" @click="selectedLog = row">详情</button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <AdminDetailDrawer
      :model-value="Boolean(selectedLog)"
      :title="selectedLog ? `短信日志 #${selectedLog.id}` : '短信日志详情'"
      :subtitle="selectedLog ? `${selectedLog.mobile || '—'} · ${formatDateTime(selectedLog.createTime)}` : ''"
      size="760px"
      :items="logList"
      :current-item="selectedLog"
      row-key="id"
      @update:model-value="(open) => { if (!open) selectedLog = null }"
      @navigate="(row) => { selectedLog = row }"
    >
      <template v-if="selectedLog" #badge>
        <AdminStatusDot :type="statusTag(selectedLog.sendStatus)" :label="statusLabel(selectedLog.sendStatus)" />
      </template>

      <template v-if="selectedLog">
        <AdminKvGrid title="发送信息" :items="detailMetaItems" />
        <AdminCodeViewer v-if="selectedLog.errorMsg" title="失败原因 / 异常详情" :value="selectedLog.errorMsg" max-height="220px" />
        <AdminCodeViewer title="短信内容" :value="selectedLog.content" placeholder="暂无短信内容" max-height="260px" />
        <AdminCodeViewer title="模板参数" :value="selectedLog.params" placeholder="无模板参数" default-tree max-height="320px" />
      </template>

      <template #footer-left>
        <el-button v-if="selectedLog" plain @click="copyToClipboard(JSON.stringify(selectedLog, null, 2))">复制完整 JSON</el-button>
      </template>
      <template #footer>
        <el-button @click="selectedLog = null">关闭</el-button>
      </template>
    </AdminDetailDrawer>
  </div>
</template>

<script setup name="SmsLog">
import AdminCodeViewer from '@/admin/components/admin_code_viewer.vue'
import AdminDetailDrawer from '@/admin/components/admin_detail_drawer.vue'
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminKvGrid from '@/admin/components/admin_kv_grid.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { listSmsLog } from '@/admin/libs/http_api.js'
import { copyToClipboard } from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const tableRef = ref(null)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')
const timeColumnWidth = ref(220)

const statusQuickOptions = [
  { label: '全部状态', value: '' },
  { label: '成功', value: '1', dot: 'success' },
  { label: '失败', value: '2', dot: 'danger' },
  { label: '待发', value: '0', dot: 'info' },
]

// 本表仅使用行内详情按钮样式、无 tooltip/popconfirm，故不引 TablePopperHost
const { btn } = useTablePopper(computed(() => appStore.size))

const logList = ref([])
const loading = ref(true)
const total = ref(0)
const selectedLog = ref(null)

const data = reactive({
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:sms_log', 10),
    mobile: undefined,
    sendStatus: undefined,
  },
})
const { queryParams } = toRefs(data)

const statusLabel = (s) => (s === '1' ? '成功' : s === '2' ? '失败' : '待发')
const statusTag = (s) => (s === '1' ? 'success' : s === '2' ? 'danger' : 'info')

const detailMetaItems = computed(() => {
  const row = selectedLog.value
  if (!row) return []
  return [
    { label: '日志编号', value: row.id, valueClass: 'font-mono tabular-nums' },
    { label: '发送状态', value: row.sendStatus, displayValue: statusLabel(row.sendStatus), dot: true, tagType: statusTag(row.sendStatus) },
    { label: '手机号', value: row.mobile, valueClass: 'font-mono tabular-nums' },
    { label: '模板编码', value: row.templateCode, valueClass: 'font-mono' },
    { label: '渠道编号', value: row.channelId || '', valueClass: 'font-mono tabular-nums' },
    { label: '模板编号', value: row.templateId || '', valueClass: 'font-mono tabular-nums' },
    { label: '发送时间', value: row.createTime ? formatDateTime(row.createTime) : '', valueClass: 'font-mono tabular-nums', nowrap: true, span: 2 },
  ]
})

const getList = async () => {
  loading.value = true
  const response = await listSmsLog(queryParams.value)
  loading.value = false
  if (!response) return
  logList.value = response.data.rows
  total.value = response.data.total
}

const handleQuery = () => {
  queryParams.value.pageNum = 1
  getList()
}

const onStatusQuickChange = (value) => {
  queryParams.value.sendStatus = value || undefined
  handleQuery()
}

const resetQuery = () => {
  queryParams.value.mobile = undefined
  queryParams.value.sendStatus = undefined
  handleQuery()
}

getList()
</script>

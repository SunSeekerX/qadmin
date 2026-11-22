<template>
  <div ref="pageRoot" class="app-container flex flex-col min-h-0" :style="{ height: isMobile ? undefined : pageHeight }">
    <div ref="toolbar" class="shrink-0 flex flex-wrap items-start gap-1 mb-3">
      <div class="flex flex-1 flex-wrap items-center gap-1 [&_.el-button+_.el-button]:!ml-0">
        <el-select v-model="filters.category" class="!field-w-36" filterable @change="search">
          <el-option label="全部分类" value="" />
          <el-option v-for="option in categories" :key="option.value" :label="option.label" :value="option.value" />
        </el-select>
        <el-select v-model="filters.hours" class="!field-w-28" filterable @change="search">
          <el-option :value="24" label="24 小时" />
          <el-option :value="168" label="7 天" />
          <el-option :value="720" label="30 天" />
          <el-option :value="2160" label="90 天" />
        </el-select>
        <el-select v-model="filters.source" class="!field-w-28" filterable clearable placeholder="来源" @change="search">
          <el-option value="frontend" label="前端" />
          <el-option value="backend" label="后端" />
        </el-select>
        <el-select v-model="filters.app" class="!field-w-32" filterable clearable placeholder="前端入口" @change="search">
          <el-option value="admin" label="管理后台" />
          <el-option value="client" label="用户端" />
        </el-select>
        <el-select v-model="filters.runtime" class="!field-w-28" filterable clearable placeholder="运行时" @change="search">
          <el-option value="browser" label="浏览器" />
          <el-option value="nest" label="NestJS" />
          <el-option value="go" label="Go" /><el-option value="rust" label="Rust" />
        </el-select>
        <el-select v-model="filters.sort" class="!field-w-32" @change="search"><el-option label="最新优先" value="time" /><el-option label="最慢优先" value="duration" /></el-select>
        <el-input v-model="filters.path" clearable placeholder="接口或页面路径" class="!field-w-52" @keyup.enter="search" />
        <el-select v-model="filters.statusCode" class="!field-w-32" clearable filterable allow-create default-first-option placeholder="HTTP 状态码" @change="search">
          <el-option v-for="status in statuses" :key="status.value" :value="status.value" :label="status.label" />
        </el-select>
        <el-button type="primary" icon="Search" :loading="loading" @click="search">搜索</el-button>
        <el-button icon="Refresh" @click="resetFilters">重置</el-button>
      </div>
      <div class="flex flex-wrap items-center gap-1 [&_.el-button+_.el-button]:!ml-0">
        <div class="flex flex-wrap gap-1">
          <el-button plain icon="Refresh" :loading="loading" @click="refresh">刷新</el-button>
          <el-button icon="CopyDocument" :disabled="loading || mutating || !selection.length" @click="copySelection">复制选中详情</el-button>
        </div>
        <div class="flex flex-wrap gap-1">
          <el-popconfirm v-if="hasPermi('monitor:errors:edit')" :title="`确认删除选中的 ${selection.length} 条错误日志?`" width="300" @confirm="deleteSelection">
            <template #reference><el-button type="danger" plain icon="Delete" :loading="mutating" :disabled="loading || mutating || !selection.length">删除选中</el-button></template>
          </el-popconfirm>
          <el-popconfirm v-if="hasPermi('monitor:errors:edit')" title="确认清空全部已保存的错误观测日志? 不受当前筛选条件限制,尚未保存的记录可能随后出现." width="360" @confirm="clearLogs">
            <template #reference><el-button type="danger" icon="Delete" :disabled="loading || mutating">清空全部</el-button></template>
          </el-popconfirm>
        </div>
      </div>
    </div>
    <div class="shrink-0 flex flex-wrap gap-x-5 gap-y-1 mb-2 text-sm text-t-secondary">
      <span>匹配 <TableMetric :value="total" /> 条</span>
      <span>前端 <TableMetric :value="counts.frontend" /></span>
      <span>后端 <TableMetric :value="counts.backend" /></span>
      <span>错误指纹 <TableMetric :value="counts.fingerprints" /></span>
      <span>已选 <TableMetric :value="selection.length" /> 条 (当前页)</span>
      <span>所有分类均保留,可选择“全部分类”查看</span>
    </div>

    <Pagination
      class="shrink-0 !mt-2" v-model:page="page" v-model:limit="pageSize" :total="total" layout="total, sizes, prev, next"
      :auto-scroll="false" storage-key="monitor:observability_errors" @pagination="paginate"
    />
    <div class="flex-1 min-h-0 max-w-[1520px]">
      <VirtualTable ref="table" :data="rows" v-loading="loading || mutating" :row-key="rowKey" :height="isMobile ? undefined : '100%'" class="monitor-table max-w-[1520px]" @selection-change="onSelectionChange" empty-text="当前筛选下没有错误记录">
        <VirtualTableColumn type="selection" width="50" :selectable="canSelect" />
        <VirtualTableColumn label="接收时间" width="210">
          <template #default="{ row }"><CopyText :value="formatTime(row.event_time)" :title="formatTime(row.event_time)" class="monitor-time monitor-number" /></template>
        </VirtualTableColumn>
        <VirtualTableColumn label="错误摘要 / 接口或页面" min-width="420"><template #default="{ row }"><div class="monitor-stack"><CopyText :value="row.message || row.stack" :title="row.message || row.stack" class="monitor-main monitor-summary" /><CopyText :value="row.path" class="monitor-sub monitor-code" nowrap /></div></template></VirtualTableColumn>
        <VirtualTableColumn label="分类 / 类型" width="180"><template #default="{ row }"><div class="monitor-stack"><CopyText :value="categoryLabel(row.category)" class="monitor-main" nowrap /><CopyText :value="errorTypeLabel(row.error_type)" :copy-value="row.error_type" class="monitor-sub" nowrap /></div></template></VirtualTableColumn>
        <VirtualTableColumn label="来源 / 运行时" width="160"><template #default="{ row }"><div class="monitor-stack"><CopyText :value="sourceLabel(row)" class="monitor-main" nowrap /><CopyText :value="monitorTable.runtimeLabel(row.runtime)" class="monitor-sub" nowrap /></div></template></VirtualTableColumn>
        <VirtualTableColumn label="HTTP / 业务码" width="160"><template #default="{ row }"><div class="monitor-stack"><CopyText :value="monitorTable.httpStatusLabel(row.status_code)" :copy-value="row.status_code" class="monitor-main monitor-number" :class="monitorTable.httpStatusClass(row.status_code)" /><div class="monitor-sub flex gap-1 min-w-0"><span class="shrink-0">业务码</span><CopyText :value="row.business_code" class="monitor-number" nowrap /></div></div></template></VirtualTableColumn>
        <VirtualTableColumn label="关联 ID / 指纹" width="230"><template #default="{ row }"><div class="monitor-stack"><CopyText :value="row.trace_id || row.client_request_id" class="monitor-code" nowrap /><div class="monitor-sub flex gap-1 min-w-0"><span class="shrink-0">指纹</span><CopyText :value="row.fingerprint" class="monitor-code" nowrap /></div></div></template></VirtualTableColumn>
        <VirtualTableColumn align="left" class-name="table-action-cell" label="操作" width="85" :fixed="isMobile ? false : 'right'">
          <template #default="{ row }"><el-button plain @click="openDetail(row)">详情</el-button></template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <el-dialog
      v-model="detailVisible"
      title="错误详情"
      width="min(1100px, 96vw)"
      class="dialog-tall [&_.el-dialog__title]:!text-sm [&_.el-dialog__title]:!font-semibold"
      append-to-body
      destroy-on-close
      @closed="clearDetail"
    >
      <div v-if="selected" class="space-y-2 text-sm text-t leading-normal">
        <div class="flex justify-end">
          <el-button icon="CopyDocument" @click="copyFullDetail">复制完整详情</el-button>
        </div>
        <div class="grid grid-cols-1 md:grid-cols-2 lg:grid-cols-3 gap-x-3 gap-y-1">
          <div v-for="field in detailFields" :key="field.key" class="min-w-0">
            <span class="text-t-secondary">{{ field.label }}:</span>
            <CopyText :value="detailValue(field)" />
          </div>
        </div>
        <div class="rounded bg-t-surface-alt p-2 border-0 border-l-3 border-solid !border-[var(--t-color-danger)]">
          <div class="mb-1 flex items-center gap-2">
            <span class="font-semibold">错误消息</span>
            <el-button link icon="CopyDocument" @click="copyField('message')">复制</el-button>
          </div>
          <pre
            class="m-0 whitespace-pre-wrap break-words [overflow-wrap:anywhere] max-h-40 overflow-auto text-sm font-mono text-t"
            >{{ detailText('message') || '-' }}</pre>
        </div>
        <el-collapse class="[--el-collapse-header-height:calc(var(--admin-font-base)_+_12px)]">
          <el-collapse-item v-for="field in textFields" :key="field.key" :name="field.key" :title="field.label">
            <el-button class="mb-1" link icon="CopyDocument" @click="copyField(field.key)">
              复制{{ field.label }}
            </el-button>
            <pre
              class="m-0 whitespace-pre-wrap break-words [overflow-wrap:anywhere] rounded bg-t-surface-alt p-2 text-sm font-mono text-t max-h-80 overflow-auto"
              >{{ detailText(field.key) || '-' }}</pre>
          </el-collapse-item>
        </el-collapse>
      </div>
    </el-dialog>
  </div>
</template>

<script setup>
import { nextTick, onBeforeUnmount, onMounted, reactive, ref, watch } from 'vue'
import { useWindowSize } from '@vueuse/core'
import { ElMessage } from 'element-plus'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermi } from '@/admin/libs/permission.js'
import { clearObservabilityErrorsApi, deleteObservabilityErrorsApi, getObservabilityErrorsApi } from '@/admin/libs/api_observability.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import { copyToClipboard } from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import useAppStore from '@/admin/store/modules/app.js'
const MOBILE_WIDTH = 992
import CopyText from '@/admin/components/CopyText/index.vue'
import TableMetric from '@/admin/components/table_metric/index.vue'
import * as monitorTable from '@/admin/libs/monitor_table.js'
import Pagination from '@/admin/components/Pagination/index.vue'

const categories = [
  { value: 'application', label: '程序错误' }, { value: 'access', label: '访问失败' },
  { value: 'environment', label: '环境异常' }, { value: 'layout', label: '布局告警' },
]
const statuses = [
  { value: '0', label: '0 / 网络失败' }, { value: '400', label: '400 / 请求错误' },
  { value: '401', label: '401 / 登录失效' }, { value: '403', label: '403 / 无权限' },
  { value: '404', label: '404 / 地址错误' }, { value: '408', label: '408 / 超时' },
  { value: '429', label: '429 / 限流' }, { value: '500', label: '500 / 内部错误' },
  { value: '502', label: '502 / 网关错误' }, { value: '521', label: '521 / 源站不可用' },
  { value: '529', label: '529 / 可重试失败' },
]
const detailFields = [
  { key: 'event_id', label: '事件 ID' }, { key: 'category', label: '分类' },
  { key: 'occurred_at', label: '发生时间', time: true }, { key: 'event_time', label: '接收时间', time: true },
  { key: 'source', label: '来源' }, { key: 'app', label: '前端入口' },
  { key: 'runtime', label: '运行时' }, { key: 'error_type', label: '类型' },
  { key: 'method', label: '请求方法' }, { key: 'path', label: '请求或资源路径' },
  { key: 'route', label: '页面或路由模板' }, { key: 'status_code', label: 'HTTP 状态码' },
  { key: 'business_code', label: '业务码' }, { key: 'duration_ms', label: '耗时(ms)' },
  { key: 'trace_id', label: 'Trace' }, { key: 'client_request_id', label: '客户端请求 ID' },
  { key: 'fingerprint', label: '错误指纹' }, { key: 'release', label: '代码版本' },
  { key: 'session_id', label: '会话' }, { key: 'client_ip', label: '客户端 IP' },
  { key: 'user_agent', label: '浏览器' },
]
const textFields = [
  { key: 'stack', label: '错误堆栈' },
  { key: 'metadata', label: '附加信息' },
]
const defaults = () => ({ category: 'application', hours: 168, source: '', runtime: '', app: '', path: '', statusCode: '', sort: 'time' })
const appStore = useAppStore()
const filters = reactive(defaults())
const applied = ref(defaults())
const rows = ref([])
const total = ref(0)
const counts = ref({ frontend: 0, backend: 0, fingerprints: 0 })
const page = ref(1)
const pageSize = ref(pagePref.initPageSize('monitor:observability_errors', 100))
const loading = ref(false)
const mutating = ref(false)
const table = ref(null)
const selection = ref([])
const snapshotEnd = ref(undefined)
const cursors = new Map([[1, '']])
let loadedPage = 1
const selected = ref(null)
const detailVisible = ref(false)
const pageRoot = ref(null)
const toolbar = ref(null)
const pageHeight = ref(undefined)
const { width, height } = useWindowSize()
const isMobile = computed(() => width.value < MOBILE_WIDTH)
let sequence = 0
let lastPageSize = pageSize.value
let observer = null
let frame = 0

const formatTime = (value) => value ? formatDateTime(value) : ''
const categoryLabel = (value) => categories.find((category) => category.value === value)?.label ?? value
const appLabel = (value) => ({ admin: '管理后台', client: '用户端' })[value] ?? value
const errorTypeLabel = (value) => ({ api_error: '接口错误', business_error: '业务失败', network_error: '网络失败', timeout_error: '请求超时', uncaught_error: '未捕获异常', resource_error: '资源加载失败', unhandled_rejection: '未处理的异步错误', vue_error: '组件错误', router_error: '路由错误', layout_warning: '布局告警', runtime_error: '运行时错误' })[value] ?? value
const sourceLabel = (row) => (row.source === 'frontend' ? '前端' : '后端') + (row.app ? ' / ' + (({ admin: '管理后台', client: '用户端' })[row.app] ?? row.app) : '')
const rowKey = (row) => row.listKey
const canSelect = () => !loading.value && !mutating.value
const onSelectionChange = (records) => { selection.value = records }
const load = async () => {
  const requestSequence = ++sequence
  const query = { ...applied.value, cursor: cursors.get(page.value), limit: pageSize.value, endTime: snapshotEnd.value }
  for (const key of ['category', 'source', 'runtime', 'app', 'path']) if (!query[key]) delete query[key]
  query.statusCode = query.statusCode === '' ? undefined : Number(query.statusCode)
  loading.value = true
  table.value?.clearSelection()
  selection.value = []
  const response = await getObservabilityErrorsApi(query)
  if (requestSequence !== sequence) return
  if (response?.code === 200 && response.data) {
    rows.value = response.data.rows.map((row, index) => ({ ...row, listKey: row.event_id || 'historic-' + query.page + '-' + index }))
    total.value = response.data.total
    counts.value = response.data.counts
    snapshotEnd.value = response.data.endTime
    loadedPage = page.value
    if (response.data.nextCursor) cursors.set(page.value + 1, response.data.nextCursor)
  } else page.value = loadedPage
  loading.value = false
}
const search = () => {
  const status = String(filters.statusCode ?? '').trim()
  if (status && (!/^\d+$/.test(status) || Number(status) > 65535)) {
    ElMessage.error('HTTP 状态码需为 0 到 65535 的整数')
    return
  }
  applied.value = { ...filters, path: filters.path.trim(), statusCode: status }
  page.value = 1
  snapshotEnd.value = undefined
  cursors.clear(); cursors.set(1, '')
  void load()
}
const refresh = () => { snapshotEnd.value = undefined; page.value = 1; cursors.clear(); cursors.set(1, ''); void load() }
const resetFilters = () => { Object.assign(filters, defaults()); search() }
const paginate = () => {
  if (lastPageSize !== pageSize.value) { page.value = 1; lastPageSize = pageSize.value; cursors.clear(); cursors.set(1, '') }
  if (!cursors.has(page.value)) { page.value = loadedPage; return }
  void load()
}
const deleteSelection = async () => {
  if (loading.value || mutating.value || !selection.value.length) return
  const records = selection.value.map((row) => ({ timestamp: row.timestamp, eventId: row.event_id, fingerprint: row.fingerprint }))
  mutating.value = true
  const response = await deleteObservabilityErrorsApi(records)
  if (response?.code === 200) ElMessage.success('选中的错误日志已删除')
  refresh()
  mutating.value = false
}
const clearLogs = async () => {
  if (loading.value || mutating.value) return
  mutating.value = true
  const response = await clearObservabilityErrorsApi()
  if (response?.code === 200) ElMessage.success('已保存的错误观测日志已清空,日志采集继续')
  refresh()
  mutating.value = false
}
const copySelection = () => copyToClipboard(JSON.stringify(selection.value.map((row) => { const copy = { ...row }; delete copy.listKey; return copy }), null, 2), { silent: true })
const openDetail = (row) => { selected.value = { ...row }; detailVisible.value = true }
const clearDetail = () => { selected.value = null }
const detailValue = (field) => {
  const value = selected.value[field.key]
  if (field.time) return formatTime(value)
  if (field.key === 'category') return categoryLabel(value)
  if (field.key === 'source') return value === 'frontend' ? '前端' : '后端'
  if (field.key === 'app') return appLabel(value)
  if (field.key === 'runtime') return monitorTable.runtimeLabel(value)
  if (field.key === 'error_type') return errorTypeLabel(value)
  return value
}
const detailText = (key) => {
  const value = selected.value?.[key] ?? ''
  if (key === 'metadata' && value) {
    try { return JSON.stringify(JSON.parse(value), null, 2) } catch { return value }
  }
  return value
}
const copyField = (key) => copyToClipboard(detailText(key), { silent: true })
const copyFullDetail = () => {
  const data = { ...selected.value }
  delete data.listKey
  return copyToClipboard(JSON.stringify(data, null, 2), { silent: true })
}
const updateHeight = () => {
  cancelAnimationFrame(frame)
  frame = requestAnimationFrame(() => {
    if (pageRoot.value) pageHeight.value = Math.max(0, height.value - pageRoot.value.getBoundingClientRect().top - 16) + 'px'
  })
}
watch([width, height, () => appStore.size], updateHeight)
onMounted(() => {
  void load()
  observer = new ResizeObserver(updateHeight)
  if (toolbar.value) observer.observe(toolbar.value)
  if (pageRoot.value?.parentElement) observer.observe(pageRoot.value.parentElement)
  nextTick(updateHeight)
})
onBeforeUnmount(() => { sequence++; cancelAnimationFrame(frame); observer?.disconnect() })
</script>

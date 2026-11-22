<template>
  <div ref="pageRoot" class="app-container flex flex-col min-h-0" :style="{ height: isMobile ? undefined : pageHeight }">
    <div ref="toolbar" class="shrink-0 space-y-3 mb-3">
      <div class="flex flex-wrap items-center gap-2">
        <el-radio-group :model-value="view" @update:model-value="switchView">
          <el-radio-button v-for="item in apiAccessViews" :key="item.name" :value="item.name">{{ item.label }}</el-radio-button>
        </el-radio-group>
        <el-button icon="Refresh" :loading="view === 'logs' ? loading : configLoading" :disabled="saving" @click="refresh">刷新</el-button>
        <span class="text-sm text-t-secondary">全局 HTTP 访问记录保留 90 天,批量写入后可查询</span>
      </div>
      <template v-if="view === 'logs'">
        <div class="flex flex-wrap gap-1 items-center [&_.el-button+_.el-button]:!ml-0">
          <el-select v-model="filters.state" filterable class="!field-w-32" @change="search">
            <el-option label="全部记录" value="" /><el-option label="慢请求" value="slow" />
            <el-option label="耗时正常" value="normal" /><el-option label="已豁免" value="exempt" />
          </el-select>
          <el-select v-model="filters.hours" filterable class="!field-w-32" @change="search">
            <el-option v-for="option in timeOptions" :key="option.value" :value="option.value" :label="option.label" />
          </el-select>
          <el-input v-model="filters.path" placeholder="路径或路由包含..." clearable class="!field-w-64" @keyup.enter="search" />
          <el-select v-model="filters.method" filterable class="!field-w-28" @change="search">
            <el-option label="全部方法" value="" /><el-option v-for="method in methods" :key="method" :label="method" :value="method" />
          </el-select>
          <el-select v-model="filters.runtime" filterable class="!field-w-28" @change="search">
            <el-option label="全部后端" value="" /><el-option label="Go" value="go" /><el-option label="Rust" value="rust" /><el-option label="Nest" value="nestjs" />
          </el-select>
          <el-select v-model="filters.statusCode" filterable allow-create default-first-option clearable placeholder="HTTP 状态码" class="!field-w-36" @change="search">
            <el-option v-for="status in statuses" :key="status" :value="status" :label="String(status)" />
          </el-select>
          <el-input-number v-model="filters.minDuration" :min="0" :max="4294967295" :precision="0" class="!field-w-32" />
          <span class="text-sm text-t-secondary">ms 以上</span>
          <el-select v-model="filters.sort" filterable class="!field-w-32" @change="search">
            <el-option label="最新优先" value="time" /><el-option label="最慢优先" value="duration" />
          </el-select>
          <el-button type="primary" icon="Search" :loading="loading" @click="search">查询</el-button>
          <el-button icon="RefreshLeft" @click="resetFilters">重置</el-button>
        </div>
        <div class="flex flex-wrap items-center gap-1 [&_.el-button+_.el-button]:!ml-0">
          <div class="flex flex-wrap gap-1">
            <el-button icon="CopyDocument" :disabled="loading || mutating || !selection.length" @click="copySelection">复制选中记录</el-button>
            <el-button v-if="hasPermi('monitor:api_access:edit')" :disabled="loading || mutating || saving || configLoading || !selection.length" @click="exemptSelection">批量豁免 API</el-button>
          </div>
          <div class="flex flex-wrap gap-1">
            <el-popconfirm v-if="hasPermi('monitor:api_access:edit')" :title="`确认删除选中的 ${selection.length} 条访问日志?`" width="300" @confirm="deleteSelection">
              <template #reference><el-button type="danger" plain icon="Delete" :loading="mutating" :disabled="loading || mutating || !selection.length">删除选中</el-button></template>
            </el-popconfirm>
            <el-popconfirm v-if="hasPermi('monitor:api_access:edit')" title="确认清空全部已保存的 API 访问日志? 不受当前筛选条件限制,尚未保存的记录可能随后出现." width="360" @confirm="clearLogs">
              <template #reference><el-button type="danger" icon="Delete" :disabled="loading || mutating">清空全部</el-button></template>
            </el-popconfirm>
          </div>
        </div>
        <div class="flex flex-wrap gap-x-5 gap-y-1 text-sm text-t-secondary">
          <span>匹配 <TableMetric :value="total" /> 条</span>
          <span>慢请求 <TableMetric :value="summary.slow" /> 条</span>
          <span>已豁免 <TableMetric :value="summary.exempt" /> 条</span>
          <span>最大耗时 <TableMetric :value="summary.maxDuration" kind="duration" /></span>
          <span>已选 <TableMetric :value="selection.length" /> 条 (当前页)</span>
        </div>
      </template>
      <template v-else>
        <div class="flex flex-wrap items-center gap-2">
          <el-button v-if="hasPermi('monitor:api_access:edit')" type="primary" icon="Check" :loading="saving" :disabled="!configLoaded || configStale || !dirty || configLoading" @click="saveConfig">保存设置</el-button>
          <el-button :disabled="!configLoaded || configStale || !dirty || saving || configLoading" @click="resetConfig">撤销修改</el-button>
          <span class="text-sm" :class="dirty ? 'text-[var(--t-color-warning)]' : 'text-t-secondary'">{{ configStatus }}</span>
        </div>
      </template>
    </div>

    <template v-if="view === 'logs'">
      <el-alert v-if="logError" title="访问日志读取失败,请重试" type="error" :closable="false" class="shrink-0 mb-2" />
      <div class="shrink-0" :inert="loading"><Pagination v-model:page="page" v-model:limit="pageSize" :total="total" layout="total, sizes, prev, next" :auto-scroll="false" storage-key="monitor:api_access" @pagination="paginate" /></div>
      <div class="flex-1 min-h-0 max-w-[1440px]">
        <VirtualTable ref="table" :data="rows" v-loading="loading || mutating" :height="isMobile ? undefined : '100%'" row-key="event_id" border class="monitor-table max-w-[1440px]" @selection-change="onSelectionChange" empty-text="当前筛选下没有访问记录">
          <VirtualTableColumn type="selection" width="50" :selectable="canSelect" />
          <VirtualTableColumn label="时间" width="210"><template #default="{ row }"><CopyText :value="formatDateTime(row.timestamp)" /></template></VirtualTableColumn>
          <VirtualTableColumn label="请求 / 执行位置" min-width="340"><template #default="{ row }"><div class="monitor-stack"><CopyText :value="row.path" class="monitor-main monitor-code" nowrap /><div class="monitor-sub flex gap-2 items-center min-w-0"><span class="shrink-0">{{ row.method }}</span><span class="shrink-0">{{ monitorTable.runtimeLabel(row.runtime) }}</span><span class="shrink-0">Worker</span><CopyText :value="row.worker_id" class="monitor-code" nowrap /></div></div></template></VirtualTableColumn>
          <VirtualTableColumn label="HTTP / 响应" width="140"><template #default="{ row }"><div class="monitor-stack"><CopyText :value="monitorTable.httpStatusLabel(row.status_code)" :copy-value="row.status_code" class="monitor-main monitor-number" :class="monitorTable.httpStatusClass(row.status_code)" /><span class="monitor-sub" :class="row.aborted ? 'monitor-danger' : ''">{{ row.aborted ? '已中断' : '已结束' }}</span></div></template></VirtualTableColumn>
          <VirtualTableColumn label="耗时 / 当时阈值" width="190" align="right"><template #default="{ row }"><div class="monitor-stack"><TableMetric :value="row.duration_ms" kind="duration" class="monitor-main" :class="row.is_slow ? 'monitor-warning' : ''" /><span class="monitor-sub">阈值 <TableMetric :value="row.threshold_ms" kind="duration" /></span></div></template></VirtualTableColumn>
          <VirtualTableColumn label="性能标记 / 豁免原因" min-width="180"><template #default="{ row }"><div class="monitor-stack"><span :class="row.is_slow ? 'monitor-warning' : 'monitor-main'" class="self-start">{{ stateLabel(row) }}</span><CopyText :value="exemptionLabel(row.exemption)" placeholder="未豁免" class="monitor-sub" nowrap /></div></template></VirtualTableColumn>
          <VirtualTableColumn label="客户端 IP" width="155"><template #default="{ row }"><CopyText :value="row.client_ip" class="monitor-code" nowrap /></template></VirtualTableColumn>
          <VirtualTableColumn align="left" class-name="table-action-cell" label="操作" width="155" :fixed="isMobile ? false : 'right'">
            <template #default="{ row }"><div class="action-btns table-action-row">
              <el-button plain @click="selected = { ...row }; detailVisible = true">详情</el-button>
              <el-button v-if="hasPermi('monitor:api_access:edit')" :disabled="saving" @click="exemptApi(row)">豁免 API</el-button>
            </div></template>
          </VirtualTableColumn>
        </VirtualTable>
      </div>
    </template>

    <div v-else class="flex-1 min-h-0 overflow-y-auto" v-loading="configLoading">
      <el-alert v-if="!configLoaded && !configLoading" title="配置读取失败,请刷新后再编辑" type="error" :closable="false" class="mb-3" />
      <el-form v-if="configLoaded && !configLoading" :model="form" :label-position="isMobile ? 'top' : 'left'" label-width="150px" :disabled="configStale || saving" class="max-w-5xl">
        <el-form-item label="访问记录"><el-switch v-model="form.enabled" active-text="启用" inactive-text="暂停采集" /></el-form-item>
        <el-form-item label="慢请求阈值">
          <div class="flex flex-wrap gap-2 items-center">
            <el-input-number v-model="form.thresholdMs" :min="1" :max="4294967295" :precision="0" :step="100" class="!field-w-40" /><span>毫秒</span>
            <span class="text-sm text-t-secondary">达到阈值且未豁免的请求标记为慢请求</span>
          </div>
        </el-form-item>
        <el-form-item label="流式响应"><el-switch v-model="form.ignoreStreams" active-text="不标慢" inactive-text="按阈值标慢" /></el-form-item>
        <el-form-item label="API 豁免">
          <div class="w-full space-y-2">
            <div class="flex flex-wrap items-center gap-2"><el-button icon="Plus" :disabled="form.exemptions.length >= 100" @click="addExemption">添加豁免</el-button><span class="text-sm text-t-secondary">{{ form.exemptions.length }} / 100 条</span></div>
            <div v-for="(rule, index) in form.exemptions" :key="index" class="flex flex-wrap items-center gap-2 p-2 border rounded">
              <el-select v-model="rule.method" filterable class="!field-w-28"><el-option label="全部方法" value="*" /><el-option v-for="method in methods" :key="method" :label="method" :value="method" /></el-select>
              <el-select v-model="rule.path" filterable allow-create default-first-option placeholder="选择或输入 /system/user/*" :class="isMobile ? '!w-full' : 'flex-1 min-w-60'">
                <el-option v-for="path in pathOptions" :key="path" :label="path" :value="path" />
              </el-select>
              <el-button type="danger" plain icon="Delete" @click="removeExemption(index)">删除</el-button>
            </div>
            <div class="text-sm text-t-secondary">路径不用填写 /api、/api-go 或 /api-nest 前缀,也不填查询参数. * 可匹配任意字符,例如 /system/user/*. 豁免请求仍记录访问日志.</div>
          </div>
        </el-form-item>
        <el-form-item label="生效范围"><span class="text-sm text-t-secondary">配置由所有 Go/NestJS/Rust 进程共享,保存后影响后续记录. 历史日志保留当时阈值与标记.</span></el-form-item>
      </el-form>
    </div>

    <el-dialog v-model="detailVisible" title="API 访问详情" width="720px" class="dialog-tall" :close-on-click-modal="false" @closed="clearDetail">
      <template v-if="selected">
        <div class="grid grid-cols-1 md:grid-cols-2 gap-x-4 gap-y-3">
          <div v-for="field in detailFields" :key="field.key" class="min-w-0"><div class="text-sm text-t-secondary mb-1">{{ field.label }}</div><CopyText :value="detailValue(field)" /></div>
        </div>
        <div class="mt-4"><div class="text-sm text-t-secondary mb-1">脱敏请求参数与正文</div><pre class="whitespace-pre-wrap break-all max-h-80 overflow-auto">{{ selected.request_params }}</pre></div>
        <div class="mt-4"><div class="text-sm text-t-secondary mb-1">查询参数</div><CopyText :value="selected.query" /></div>
        <div class="mt-4"><div class="text-sm text-t-secondary mb-1">User-Agent</div><CopyText :value="selected.user_agent" /></div>
      </template>
      <template #footer><el-button icon="CopyDocument" @click="copyDetail">复制记录</el-button><el-button @click="detailVisible = false">关闭</el-button></template>
    </el-dialog>
  </div>
</template>

<script setup>
import { computed, reactive, ref, watch, nextTick, onMounted, onBeforeUnmount } from 'vue'
import { useRoute, useRouter } from 'vue-router'
import { useWindowSize } from '@vueuse/core'
import { ElMessage } from 'element-plus'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as apis from '@/admin/libs/api_observability.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import { copyToClipboard } from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermi } from '@/admin/libs/permission.js'
import useAppStore from '@/admin/store/modules/app.js'
const MOBILE_WIDTH = 992
import CopyText from '@/admin/components/CopyText/index.vue'
import TableMetric from '@/admin/components/table_metric/index.vue'
import * as monitorTable from '@/admin/libs/monitor_table.js'
import Pagination from '@/admin/components/Pagination/index.vue'
import { apiAccessViews, activeApiAccessView } from './tab_routes.js'

const methods = ['GET', 'POST', 'PUT', 'PATCH', 'DELETE', 'HEAD', 'OPTIONS']
const statuses = [200, 201, 204, 400, 401, 403, 404, 408, 429, 500, 502, 503, 504, 529]
const timeOptions = [{ value: 1, label: '最近 1 小时' }, { value: 6, label: '最近 6 小时' }, { value: 24, label: '最近 24 小时' }, { value: 168, label: '最近 7 天' }, { value: 336, label: '最近 14 天' }, { value: 720, label: '最近 30 天' }, { value: 2160, label: '最近 90 天' }]
const detailFields = [
  { key: 'timestamp', label: '结束时间' }, { key: 'user_id', label: '用户 ID' }, { key: 'event_id', label: '记录 ID' },
  { key: 'method', label: '请求方法' }, { key: 'path', label: '请求路径' },
  { key: 'route', label: '路由模板' }, { key: 'status_code', label: 'HTTP 状态码' },
  { key: 'duration_ms', label: '耗时(ms)' }, { key: 'threshold_ms', label: '当时阈值(ms)' },
  { key: 'runtime', label: '后端' }, { key: 'worker_id', label: 'Worker' },
  { key: 'exemption', label: '豁免原因' }, { key: 'client_ip', label: '客户端 IP' },
  { key: 'trace_id', label: 'Trace ID' }, { key: 'client_request_id', label: '客户端请求 ID' },
]
const defaults = () => ({ hours: 24, path: '', method: '', runtime: '', state: '', statusCode: '', minDuration: 0, sort: 'time' })
const blankConfig = () => ({ enabled: false, thresholdMs: 2000, ignoreStreams: true, exemptions: [] })
const cloneConfig = (config) => ({ ...config, exemptions: config.exemptions.map((rule) => ({ ...rule })) })
const route = useRoute()
const router = useRouter()
const appStore = useAppStore()
const { width, height } = useWindowSize()
const isMobile = computed(() => width.value < MOBILE_WIDTH)
const view = computed(() => activeApiAccessView(route.path))
const filters = reactive(defaults())
const applied = ref(defaults())
const rows = ref([])
const total = ref(0)
const summary = ref({ slow: 0, exempt: 0, maxDuration: 0 })
const loading = ref(false)
const mutating = ref(false)
const table = ref(null)
const selection = ref([])
const logError = ref(false)
const page = ref(1)
const pageSize = ref(pagePref.initPageSize('monitor:api_access', 100))
const endTime = ref(undefined)
const cursors = new Map([[1, '']])
const form = reactive(blankConfig())
const configSnapshot = ref(null)
const configLoaded = ref(false)
const configLoading = ref(false)
const configStale = ref(false)
const saving = ref(false)
const dirty = computed(() => configLoaded.value && JSON.stringify(form) !== JSON.stringify(configSnapshot.value))
const configStatus = computed(() => configStale.value ? '保存结果待确认,请刷新读取' : !configLoaded.value ? '配置未加载' : dirty.value ? '有未保存修改' : '设置已保存')
const pathOptions = computed(() => [...new Set([...rows.value.map((row) => row.route), ...form.exemptions.map((rule) => rule.path)].filter(Boolean))])
const selected = ref(null)
const detailVisible = ref(false)
const pageRoot = ref(null)
const toolbar = ref(null)
const pageHeight = ref(undefined)
let sequence = 0
let lastPageSize = pageSize.value
let observer = null
let frame = 0
let configPending = null
let nextCursor = ''
let loadedPage = 1

const switchView = (name) => router.push(`${route.path.replace(/\/(logs|settings)$/, '')}/${name}`)
const stateLabel = (row) => row.is_slow ? '慢请求' : row.exemption ? '已豁免' : '耗时正常'
const exemptionLabel = (value) => value === 'stream' ? '流式响应' : value
const canSelect = () => !loading.value && !mutating.value
const onSelectionChange = (records) => { selection.value = records }
const resetPaging = () => {
  page.value = 1; loadedPage = 1; cursors.clear(); cursors.set(1, ''); endTime.value = undefined; nextCursor = ''
  rows.value = []; total.value = 0; summary.value = { slow: 0, exempt: 0, maxDuration: 0 }
}
const load = async () => {
  const current = ++sequence
  const query = { ...applied.value, pageSize: pageSize.value, cursor: cursors.get(page.value), endTime: endTime.value }
  query.statusCode = query.statusCode === '' ? undefined : Number(query.statusCode)
  loading.value = true
  table.value?.clearSelection()
  selection.value = []
  logError.value = false
  const response = await apis.getApiAccessLogsApi(query)
  if (current !== sequence) return
  loading.value = false
  if (response?.code !== 200 || !response.data) { page.value = loadedPage; logError.value = true; return }
  loadedPage = page.value
  rows.value = response.data.rows
  total.value = response.data.total
  summary.value = response.data.summary
  endTime.value = response.data.endTime
  nextCursor = response.data.nextCursor
  if (nextCursor) cursors.set(page.value + 1, nextCursor)
}
const search = () => {
  const status = String(filters.statusCode ?? '').trim()
  if (status && (!/^\d+$/.test(status) || Number(status) > 599)) { ElMessage.error('HTTP 状态码需为 0 到 599 的整数'); return }
  applied.value = { ...filters, path: filters.path.trim(), statusCode: status, minDuration: filters.minDuration ?? 0 }
  resetPaging()
  void load()
}
const resetFilters = () => { Object.assign(filters, defaults()); search() }
const paginate = () => {
  if (pageSize.value !== lastPageSize) { lastPageSize = pageSize.value; resetPaging() }
  if (!cursors.has(page.value)) { page.value = loadedPage; return }
  void load()
}
const deleteSelection = async () => {
  if (loading.value || mutating.value || !selection.value.length) return
  const records = selection.value.map((row) => ({ timestamp: row.timestamp, eventId: row.event_id }))
  mutating.value = true
  const response = await apis.deleteApiAccessLogsApi(records)
  if (response?.code === 200) ElMessage.success('选中的访问日志已删除')
  resetPaging()
  void load()
  mutating.value = false
}
const clearLogs = async () => {
  if (loading.value || mutating.value) return
  mutating.value = true
  const response = await apis.clearApiAccessLogsApi()
  if (response?.code === 200) ElMessage.success('已保存的 API 访问日志已清空,日志采集继续')
  resetPaging()
  void load()
  mutating.value = false
}
const copySelection = () => copyToClipboard(JSON.stringify(selection.value, null, 2), { silent: true })
const loadConfig = () => {
  if (configPending) return configPending
  configLoading.value = true
  configPending = apis.getApiAccessConfigApi().then((response) => {
    if (response?.code !== 200 || !response.data) { configLoaded.value = false; return false }
    const fresh = cloneConfig(response.data)
    configSnapshot.value = cloneConfig(fresh)
    Object.assign(form, fresh)
    configLoaded.value = true
    configStale.value = false
    return true
  }).finally(() => { configLoading.value = false; configPending = null })
  return configPending
}
const resetConfig = () => { if (configSnapshot.value) Object.assign(form, cloneConfig(configSnapshot.value)) }
const refresh = () => {
  if (view.value === 'logs') { resetPaging(); void load() }
  else if (dirty.value && !configStale.value) ElMessage.info('请先保存或撤销修改后再刷新')
  else void loadConfig()
}
const addExemption = () => form.exemptions.push({ method: '*', path: '' })
const removeExemption = (index) => form.exemptions.splice(index, 1)
const saveConfig = async () => {
  if (!configLoaded.value || configStale.value || configLoading.value || saving.value) return
  if (!Number.isInteger(form.thresholdMs) || form.thresholdMs < 1 || form.thresholdMs > 4294967295) { ElMessage.error('阈值须为 1 到 4294967295 毫秒'); return }
  if (form.exemptions.some((rule) => !rule.path.startsWith('/') || /[?\r\n\t ]/.test(rule.path))) { ElMessage.error('豁免路径须以 / 开头,不包含查询参数或空格'); return }
  saving.value = true
  const payload = cloneConfig(form)
  const response = await apis.updateApiAccessConfigApi(payload)
  saving.value = false
  if (response?.code !== 200 || !response.data) { configStale.value = true; return }
  const saved = cloneConfig(response.data)
  configSnapshot.value = cloneConfig(saved)
  Object.assign(form, saved)
  ElMessage.success('设置已保存,后续访问使用新阈值和豁免规则')
}
const exemptApis = async (records) => {
  if (!hasPermi('monitor:api_access:edit') || saving.value) return
  if ((!configLoaded.value || configStale.value) && !(await loadConfig())) return
  const additions = []
  for (const row of records) {
    const path = row.route && !row.route.includes('*') ? row.route : row.path
    if (![...form.exemptions, ...additions].some((rule) => rule.method === row.method && rule.path === path)) additions.push({ method: row.method, path })
  }
  if (form.exemptions.length + additions.length > 100) { ElMessage.warning(`新增 ${additions.length} 条后会超过 100 条豁免上限,请减少选择`); return }
  form.exemptions.push(...additions)
  await switchView('settings')
  ElMessage.info(`已添加 ${additions.length} 条豁免规则,保存后生效`)
}
const exemptApi = (row) => exemptApis([row])
const exemptSelection = () => exemptApis([...selection.value])
const clearDetail = () => { selected.value = null }
const detailValue = (field) => field.key === 'timestamp' ? formatDateTime(selected.value.timestamp) : field.key === 'exemption' ? exemptionLabel(selected.value.exemption) : field.key === 'runtime' ? monitorTable.runtimeLabel(selected.value.runtime) : String(selected.value[field.key] ?? '')
const copyDetail = () => copyToClipboard(JSON.stringify(selected.value, null, 2), { silent: true })
const updateHeight = () => {
  cancelAnimationFrame(frame)
  frame = requestAnimationFrame(() => { if (pageRoot.value) pageHeight.value = `${Math.max(0, height.value - pageRoot.value.getBoundingClientRect().top - 16)}px` })
}
watch(view, (value) => { if (value === 'settings' && !configLoaded.value) void loadConfig(); else if (value === 'logs' && !rows.value.length) void load(); nextTick(updateHeight) })
watch([width, height, () => appStore.size], updateHeight)
onMounted(() => {
  if (view.value === 'settings') void loadConfig(); else void load()
  observer = new ResizeObserver(updateHeight)
  if (toolbar.value) observer.observe(toolbar.value)
  if (pageRoot.value?.parentElement) observer.observe(pageRoot.value.parentElement)
  nextTick(updateHeight)
})
onBeforeUnmount(() => { sequence++; cancelAnimationFrame(frame); observer?.disconnect() })
</script>

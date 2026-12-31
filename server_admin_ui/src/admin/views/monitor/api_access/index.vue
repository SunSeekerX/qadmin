<template>
  <div class="app-container relative flex flex-col gap-2 min-h-0" :class="isMobile ? 'h-auto' : 'md:h-full'">
    <TimeColumnProbe v-model="timeWidth" />

    <AdminFilterBar
      :applied-key="applied"
      v-if="view === 'logs'"
      :quick-options="stateQuickOptions"
      :quick-value="filters.state"
      quick-label="状态"
      :disabled="mutating"
      @quick-change="onStateQuickChange"
      @submit="search"
    >
      <template #headerRight>
        <el-radio-group :model-value="view" @update:model-value="switchView">
          <el-radio-button v-for="item in apiAccessViews" :key="item.name" :value="item.name">
            <span>{{ item.label }}</span>
            <span v-if="item.name === 'settings' && configDiff.totalCount.value > 0" :class="['config-diff-badge ml-1.5', view === item.name && 'config-diff-badge--inverse']">{{ configDiff.totalCount.value }}</span>
          </el-radio-button>
        </el-radio-group>
      </template>

      <el-select v-model="filters.hours" filterable aria-label="时间范围" data-filter-default="最近 24 小时" class="!field-w-32" @change="search">
        <el-option v-for="option in timeOptions" :key="option.value" :value="option.value" :label="option.label" />
      </el-select>
      <el-input v-model="filters.path" placeholder="路径或路由包含..." aria-label="请求路径" clearable class="!field-w-52" @clear="search" />
      <el-select v-model="filters.method" filterable clearable value-on-clear="" placeholder="全部方法" aria-label="请求方法" class="!field-w-28" @change="search">
        <el-option v-for="method in methods" :key="method" :label="method" :value="method" />
      </el-select>
      <el-select v-model="filters.runtime" filterable clearable value-on-clear="" placeholder="全部后端" aria-label="后端运行时" class="!field-w-28" @change="search">
        <el-option label="Go" value="go" />
        <el-option label="Rust" value="rust" />
        <el-option label="Nest" value="nestjs" />
      </el-select>
      <el-select
        v-model="filters.statusCode"
        filterable
        allow-create
        default-first-option
        clearable
        value-on-clear=""
        placeholder="HTTP 状态码"
        aria-label="HTTP 状态码"
        class="!field-w-32"
        @change="search"
      >
        <el-option v-for="status in statuses" :key="status" :value="status" :label="String(status)" />
      </el-select>
      <div class="inline-flex items-center gap-1.5">
        <el-input-number v-model="filters.minDuration" :min="0" :max="4294967295" :precision="0" controls-position="right" aria-label="最小耗时" class="!field-w-28" />
        <span class="text-t-secondary whitespace-nowrap">ms+</span>
      </div>
      <el-select v-model="filters.sort" filterable aria-label="排序方式" data-filter-ignore class="!field-w-28" @change="changeLogSort">
        <el-option label="最新优先" value="time" />
        <el-option label="最慢优先" value="duration" />
      </el-select>

      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">查询</el-button>
        <el-button @click="resetFilters">重置</el-button>
        <el-button icon="Refresh" :loading="loading" :disabled="saving" @click="refresh">刷新</el-button>
        <template v-if="hasPermi('monitor:api_access:edit')">
          <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
          <el-popconfirm
            title="确认清空全部已保存的 API 访问日志? 不受当前筛选条件限制,尚未保存的记录可能随后出现."
            width="360"
            @confirm="clearLogs"
          >
            <template #reference>
              <el-button type="danger" plain icon="Delete" :disabled="loading || mutating">清空全部</el-button>
            </template>
          </el-popconfirm>
        </template>
      </template>
    </AdminFilterBar>

    <AdminFilterBar v-else :show-form="false">
      <template #quick>
        <el-button
          v-if="hasPermi('monitor:api_access:edit')"
          type="primary"
          icon="Check"
          :loading="saving"
          :disabled="!configLoaded || configStale || !dirty || configLoading"
          @click="saveConfig"
        >保存设置</el-button>
        <el-button :disabled="!configLoaded || configStale || !dirty || saving || configLoading" @click="resetConfig">撤销修改</el-button>
        <el-button icon="Refresh" :loading="configLoading" :disabled="saving" @click="refresh">刷新</el-button>
        <AdminStatusDot
          :type="configStale ? 'danger' : !configLoaded ? 'info' : dirty ? 'warning' : 'success'"
          :label="configStatus"
        />
      </template>
      <template #headerRight>
        <el-radio-group :model-value="view" @update:model-value="switchView">
          <el-radio-button v-for="item in apiAccessViews" :key="item.name" :value="item.name">
            <span>{{ item.label }}</span>
            <span v-if="item.name === 'settings' && configDiff.totalCount.value > 0" :class="['config-diff-badge ml-1.5', view === item.name && 'config-diff-badge--inverse']">{{ configDiff.totalCount.value }}</span>
          </el-radio-button>
        </el-radio-group>
      </template>
    </AdminFilterBar>

    <template v-if="view === 'logs'">
      <div class="shrink-0 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 flex flex-wrap items-center gap-2 [&_.el-button+_.el-button]:!ml-0">
        <span class="text-[var(--el-text-color-secondary)] tabular-nums">已选 <TableMetric :value="selection.length" /> 条 (当前页)</span>
        <el-button icon="CopyDocument" :disabled="loading || mutating || !selection.length" @click="copySelection">复制选中记录</el-button>
        <el-button
          v-if="hasPermi('monitor:api_access:edit')"
          :disabled="loading || mutating || saving || configLoading || !selection.length"
          @click="exemptSelection"
        >批量豁免 API</el-button>
        <el-popconfirm
          v-if="hasPermi('monitor:api_access:edit')"
          :title="`确认删除选中的 ${selection.length} 条访问日志?`"
          width="300"
          @confirm="deleteSelection"
        >
          <template #reference>
            <el-button type="danger" plain icon="Delete" :loading="mutating" :disabled="loading || mutating || !selection.length">删除选中</el-button>
          </template>
        </el-popconfirm>
      </div>

      <el-alert v-if="logError" title="访问日志读取失败,请重试" type="error" :closable="false" class="shrink-0" />

      <div class="shrink-0 flex flex-wrap items-center justify-between gap-2">
        <div :inert="loading">
          <Pagination
            v-model:page="page"
            v-model:limit="pageSize"
            :total="total"
            layout="total, sizes, prev, next"
            :auto-scroll="false"
            storage-key="monitor:api_access"
            @pagination="paginate"
          />
        </div>
        <div class="flex flex-wrap items-center gap-x-4 gap-y-1 text-t-secondary">
          <span>匹配 <TableMetric :value="total" /> 条</span>
          <span>慢请求 <TableMetric :value="summary.slow" /> 条</span>
          <span>已豁免 <TableMetric :value="summary.exempt" /> 条</span>
          <span>最大耗时 <TableMetric :value="summary.maxDuration" kind="duration" /></span>
        </div>
      </div>

      <div class="md:flex-1 md:min-h-0">
        <VirtualTable
          ref="table"
          :default-sort="{ prop: filters.sort, order: 'descending' }"
          :data="rows"
          v-loading="loading || mutating"
          :height="isMobile ? '80dvh' : '100%'"
          row-key="event_id"
          border
          class="monitor-table"
          empty-text="当前筛选下没有访问记录"
          @sort-change="headerSort"
          @selection-change="onSelectionChange"
        >
          <VirtualTableColumn type="selection" width="48" :selectable="canSelect" />
          <VirtualTableColumn label="时间" prop="time" sortable="custom" :sort-orders="['descending']" :width="timeWidth">
            <template #default="{ row }">
              <CopyText :value="row.timestamp ? formatDateTime(row.timestamp) : ''" class="font-mono tabular-nums" nowrap />
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="方法 / 路径" min-width="245">
            <template #default="{ row }">
              <div class="monitor-stack">
                <div class="flex items-center gap-1.5 min-w-0">
                  <span :class="tag({ type: methodTagType(row.method), effect: 'plain' })" class="shrink-0 font-mono">{{ row.method }}</span>
                  <CopyText :value="row.path" class="monitor-main monitor-code font-mono min-w-0" nowrap />
                </div>
                <div class="monitor-sub flex gap-2 items-center min-w-0">
                  <span class="shrink-0">{{ monitorTable.runtimeLabel(row.runtime) }}</span>
                  <span class="shrink-0">Worker</span>
                  <CopyText :value="row.worker_id" class="monitor-code font-mono min-w-0" nowrap />
                </div>
              </div>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="状态 / 标记" min-width="150">
            <template #default="{ row }">
              <div class="monitor-stack">
                <div class="flex items-center gap-1.5 min-w-0">
                  <CopyText
                    :value="monitorTable.httpStatusLabel(row.status_code)"
                    :copy-value="row.status_code"
                    class="monitor-main monitor-number shrink-0"
                    :class="monitorTable.httpStatusClass(row.status_code)"
                    nowrap
                  />
                  <span class="monitor-sub shrink-0" :class="row.aborted ? 'monitor-danger' : ''">{{ row.aborted ? '已中断' : '已结束' }}</span>
                </div>
                <div class="flex items-center gap-1.5 min-w-0">
                  <AdminStatusDot :type="stateDotType(row)" :label="stateLabel(row)" class="shrink-0" />
                  <CopyText v-if="row.exemption" :value="exemptionLabel(row.exemption)" class="monitor-sub min-w-0" nowrap />
                </div>
              </div>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn prop="duration" sortable="custom" :sort-orders="['descending']" label="耗时 / 阈值" width="148" align="right">
            <template #default="{ row }">
              <div class="monitor-stack items-end">
                <TableMetric :value="row.duration_ms" kind="duration" class="monitor-main" :class="row.is_slow ? 'monitor-warning' : ''" />
                <span class="monitor-sub whitespace-nowrap">阈值 <TableMetric :value="row.threshold_ms" kind="duration" /></span>
              </div>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="请求者 / IP" min-width="150">
            <template #default="{ row }">
              <div class="monitor-stack">
                <CopyText :value="row.client_ip" class="monitor-code font-mono" nowrap />
                <div class="monitor-sub flex items-center gap-1 min-w-0">
                  <span class="shrink-0">用户</span>
                  <CopyText :value="row.user_id" placeholder="匿名" class="font-mono min-w-0" nowrap />
                </div>
              </div>
            </template>
          </VirtualTableColumn>
          <!-- 操作列纯 HTML button + 整格事件委托，机制见 libs/table_popper.js -->
          <VirtualTableColumn class-name="table-action-cell" align="left" label="操作" width="156" :fixed="isMobile ? false : 'right'">
            <template #default="{ row }">
              <div class="table-action-row" @click="onActionClick($event, row)">
                <button type="button" :class="btn({ plain: true, type: 'info' })" data-act="detail">详情</button>
                <button
                  v-if="hasPermi('monitor:api_access:edit')"
                  type="button"
                  :class="btn({ plain: true, disabled: saving })"
                  :disabled="saving"
                  data-act="exempt"
                >豁免 API</button>
              </div>
            </template>
          </VirtualTableColumn>
        </VirtualTable>
      </div>
    </template>

    <div v-else class="flex-1 min-h-0 overflow-y-auto" v-loading="configLoading">
      <el-alert v-if="!configLoaded && !configLoading" title="配置读取失败,请刷新后再编辑" type="error" :closable="false" class="mb-3" />
      <el-form
        v-if="configLoaded && !configLoading"
        v-config-diff="configDiff" :inert="saving"
        :model="form"
        :label-position="isMobile ? 'top' : 'left'"
        label-width="150px"
        :disabled="configStale || saving"
        class="max-w-5xl"
      >
        <el-form-item label="访问记录" data-config-key="enabled"><el-switch v-model="form.enabled" active-text="启用" inactive-text="暂停采集" /></el-form-item>
        <el-form-item label="慢请求阈值" data-config-key="thresholdMs">
          <div class="flex flex-wrap gap-2 items-center">
            <el-input-number v-model="form.thresholdMs" :min="1" :max="4294967295" :precision="0" :step="100" class="!field-w-40" />
            <span>毫秒</span>
            <span class="text-t-secondary">达到阈值且未豁免的请求标记为慢请求</span>
          </div>
        </el-form-item>
        <el-form-item label="流式响应" data-config-key="ignoreStreams"><el-switch v-model="form.ignoreStreams" active-text="不标慢" inactive-text="按阈值标慢" /></el-form-item>
        <el-form-item label="API 豁免" data-config-key="exemptions">
          <div class="w-full space-y-2">
            <div class="flex flex-wrap items-center gap-2">
              <el-button icon="Plus" :disabled="form.exemptions.length >= 100" @click="addExemption">添加豁免</el-button>
              <span class="text-t-secondary tabular-nums">{{ form.exemptions.length }} / 100 条</span>
            </div>
            <div v-for="(rule, index) in form.exemptions" :key="index" class="flex flex-wrap items-center gap-2 p-2 border border-solid border-[var(--el-border-color-lighter)] rounded-lg">
              <el-select v-model="rule.method" filterable class="!field-w-28">
                <el-option label="全部方法" value="*" />
                <el-option v-for="method in methods" :key="method" :label="method" :value="method" />
              </el-select>
              <el-select
                v-model="rule.path"
                filterable
                allow-create
                default-first-option
                placeholder="选择或输入 /system/user/*"
                :class="isMobile ? '!w-full' : 'flex-1 min-w-60'"
              >
                <el-option v-for="path in pathOptions" :key="path" :label="path" :value="path" />
              </el-select>
              <el-button type="danger" plain icon="Delete" @click="removeExemption(index)">删除</el-button>
            </div>
            <div class="text-t-secondary">路径不用填写 /api、/api-go 或 /api-nest 前缀,也不填查询参数. * 可匹配任意字符,例如 /system/user/*. 豁免请求仍记录访问日志.</div>
          </div>
        </el-form-item>
        <el-form-item label="生效范围">
          <span class="text-t-secondary">配置由所有 Go/NestJS/Rust 进程共享,保存后影响后续记录. 历史日志保留当时阈值与标记.</span>
        </el-form-item>
      </el-form>
    </div>

    <AdminDetailDrawer
      :model-value="detailVisible"
      title="API 访问详情"
      :subtitle="selected ? `${selected.method} ${selected.path}` : ''"
      size="780px"
      :items="rows"
      :current-item="selected"
      row-key="event_id"
      @update:model-value="onDetailVisibleChange"
      @navigate="onDetailNavigate"
    >
      <template v-if="selected" #badge>
        <AdminStatusDot :type="stateDotType(selected)" :label="stateLabel(selected)" />
        <el-tag
          :type="selected.status_code >= 500 ? 'danger' : selected.status_code >= 400 ? 'warning' : 'success'"
          effect="light"
          class="font-mono"
        >{{ monitorTable.httpStatusLabel(selected.status_code) }}</el-tag>
      </template>

      <template v-if="selected">
        <AdminKvGrid title="请求与执行信息" :items="detailKvItems" />
        <AdminCodeViewer title="脱敏请求参数与正文" :value="selected.request_params" placeholder="无请求参数或正文" default-tree max-height="360px" />
        <AdminCodeViewer v-if="selected.query" title="查询参数" :value="selected.query" placeholder="无查询参数" max-height="180px" />
      </template>

      <template #footer-left>
        <el-button v-if="selected" plain icon="CopyDocument" @click="copyDetail">复制完整 JSON</el-button>
        <el-button
          v-if="selected && hasPermi('monitor:api_access:edit')"
          plain
          :disabled="saving"
          @click="exemptFromDetail"
        >豁免此 API</el-button>
      </template>
      <template #footer>
        <el-button @click="detailVisible = false">关闭</el-button>
      </template>
    </AdminDetailDrawer>
  </div>
</template>

<script setup>
import { computed, onBeforeUnmount, onMounted, reactive, ref, watch } from 'vue'
import { useRoute, useRouter } from 'vue-router'
import { useWindowSize } from '@vueuse/core'
import { ElMessage } from 'element-plus'

import AdminCodeViewer from '@/admin/components/admin_code_viewer.vue'
import AdminDetailDrawer from '@/admin/components/admin_detail_drawer.vue'
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminKvGrid from '@/admin/components/admin_kv_grid.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import Pagination from '@/admin/components/Pagination/index.vue'
import TableMetric from '@/admin/components/table_metric/index.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as apis from '@/admin/libs/api_observability.js'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import { copyToClipboard } from '@/admin/libs/modal.js'
import * as monitorTable from '@/admin/libs/monitor_table.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermi } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import { activeApiAccessView, apiAccessViews } from './tab_routes.js'

const MOBILE_WIDTH = 992
const methods = ['GET', 'POST', 'PUT', 'PATCH', 'DELETE', 'HEAD', 'OPTIONS']
const statuses = [200, 201, 204, 400, 401, 403, 404, 408, 429, 500, 502, 503, 504, 529]
const timeOptions = [
  { value: 1, label: '最近 1 小时' },
  { value: 6, label: '最近 6 小时' },
  { value: 24, label: '最近 24 小时' },
  { value: 168, label: '最近 7 天' },
  { value: 336, label: '最近 14 天' },
  { value: 720, label: '最近 30 天' },
  { value: 2160, label: '最近 90 天' },
]
const stateQuickOptions = [
  { label: '全部记录', value: '' },
  { label: '慢请求', value: 'slow', dot: 'warning' },
  { label: '耗时正常', value: 'normal', dot: 'success' },
  { label: '已豁免', value: 'exempt', dot: 'info' },
]
const defaults = () => ({ hours: 24, path: '', method: '', runtime: '', state: '', statusCode: '', minDuration: 0, sort: 'time' })
const blankConfig = () => ({ enabled: false, thresholdMs: 2000, ignoreStreams: true, exemptions: [] })
const cloneConfig = (config) => ({ ...config, exemptions: (config.exemptions || []).map((rule) => ({ ...rule })) })

const route = useRoute()
const router = useRouter()
const appStore = useAppStore()
const { btn, tag } = useTablePopper(computed(() => appStore.size))
const { width } = useWindowSize()
const isMobile = computed(() => width.value < MOBILE_WIDTH)
const view = computed(() => activeApiAccessView(route.path))
const timeWidth = ref(230)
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
const configDiff = useConfigDiff(form, blankConfig(), {
  enabled: configLoaded,
  savedSource: configSnapshot,
  saving: () => saving.value || configStale.value,
})
const configLoading = ref(false)
const configStale = ref(false)
const saving = ref(false)
for (const key of ['enabled', 'thresholdMs', 'ignoreStreams', 'exemptions']) {
  watch(() => form[key], () => configDiff.clearErrors(key), { deep: true })
}
const dirty = computed(() => configLoaded.value && JSON.stringify(form) !== JSON.stringify(configSnapshot.value))
const configStatus = computed(() => (configStale.value ? '保存结果待确认,请刷新读取' : !configLoaded.value ? '配置未加载' : dirty.value ? '有未保存修改' : '设置已保存'))
const pathOptions = computed(() => [...new Set([...rows.value.map((row) => row.route), ...form.exemptions.map((rule) => rule.path)].filter(Boolean))])
const selected = ref(null)
const detailVisible = ref(false)
let sequence = 0
let lastPageSize = pageSize.value
let configPending = null
let nextCursor = ''
let loadedPage = 1

const switchView = (name) => router.push(`${route.path.replace(/\/(logs|settings)$/, '')}/${name}`)
const stateLabel = (row) => (row.is_slow ? '慢请求' : row.exemption ? '已豁免' : '耗时正常')
const stateDotType = (row) => (row.is_slow ? 'warning' : row.exemption ? 'info' : 'success')
const exemptionLabel = (value) => (value === 'stream' ? '流式响应' : value)
const methodTagType = (method) => ({ GET: 'info', POST: 'primary', PUT: 'warning', PATCH: 'warning', DELETE: 'danger' })[String(method || '').toUpperCase()] ?? 'info'
const canSelect = () => !loading.value && !mutating.value
const onSelectionChange = (records) => { selection.value = records }

const detailKvItems = computed(() => {
  const row = selected.value
  if (!row) return []
  return [
    { label: '结束时间', value: row.timestamp ? formatDateTime(row.timestamp) : '', valueClass: 'font-mono tabular-nums', nowrap: true },
    { label: '响应状态', value: row.aborted ? '已中断' : '已结束', dot: true, tagType: row.aborted ? 'danger' : 'success' },
    { label: 'HTTP 状态码', value: monitorTable.httpStatusLabel(row.status_code), valueClass: `font-mono tabular-nums ${monitorTable.httpStatusClass(row.status_code)}` },
    { label: '耗时 / 当时阈值', value: `${row.duration_ms ?? 0} ms / ${row.threshold_ms ?? 0} ms`, valueClass: 'font-mono tabular-nums' },
    { label: '请求方法', value: row.method, tag: Boolean(row.method), tagType: methodTagType(row.method), valueClass: 'font-mono' },
    { label: '后端 / Worker', value: `${monitorTable.runtimeLabel(row.runtime)} · ${row.worker_id || '-'}`, valueClass: 'font-mono' },
    { label: '请求路径', value: row.path, valueClass: 'font-mono', span: 2 },
    { label: '路由模板', value: row.route, valueClass: 'font-mono', span: 2 },
    { label: '客户端 IP', value: row.client_ip, valueClass: 'font-mono' },
    { label: '用户 ID', value: row.user_id, valueClass: 'font-mono', placeholder: '匿名' },
    { label: '豁免原因', value: exemptionLabel(row.exemption), placeholder: '未豁免' },
    { label: '记录 ID', value: row.event_id, valueClass: 'font-mono' },
    { label: 'Trace ID', value: row.trace_id, valueClass: 'font-mono', span: 2 },
    { label: '客户端请求 ID', value: row.client_request_id, valueClass: 'font-mono', span: 2 },
    { label: 'User-Agent', value: row.user_agent, span: 2 },
  ]
})

const resetPaging = () => {
  page.value = 1
  loadedPage = 1
  cursors.clear()
  cursors.set(1, '')
  endTime.value = undefined
  nextCursor = ''
  rows.value = []
  total.value = 0
  summary.value = { slow: 0, exempt: 0, maxDuration: 0 }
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
  if (response?.code !== 200 || !response.data) {
    page.value = loadedPage
    logError.value = true
    return
  }
  loadedPage = page.value
  rows.value = response.data.rows ?? []
  total.value = response.data.total ?? 0
  const rawSummary = response.data.summary ?? {}
  summary.value = {
    slow: rawSummary.slow ?? 0,
    exempt: rawSummary.exempt ?? 0,
    maxDuration: rawSummary.maxDuration ?? 0,
  }
  endTime.value = response.data.endTime
  nextCursor = response.data.nextCursor ?? ''
  if (nextCursor) cursors.set(page.value + 1, nextCursor)
}

const search = () => {
  const status = String(filters.statusCode ?? '').trim()
  if (status && (!/^\d+$/.test(status) || Number(status) > 599)) {
    ElMessage.error('HTTP 状态码需为 0 到 599 的整数')
    return
  }
  applied.value = { ...filters, path: filters.path.trim(), statusCode: status, minDuration: filters.minDuration ?? 0 }
  resetPaging()
  void load()
}

const onStateQuickChange = (value) => {
  filters.state = value
  search()
}

const resetFilters = () => {
  Object.assign(filters, defaults())
  search()
}

const headerSort = ({ prop }) => {
  if (mutating.value) return
  filters.sort = prop
  search()
}

const changeLogSort = () => table.value?.sort(filters.sort, 'descending')

const paginate = () => {
  if (pageSize.value !== lastPageSize) {
    lastPageSize = pageSize.value
    resetPaging()
  }
  if (!cursors.has(page.value)) {
    page.value = loadedPage
    return
  }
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
    if (response?.code !== 200 || !response.data) {
      configLoaded.value = false
      return false
    }
    const fresh = cloneConfig(response.data)
    configSnapshot.value = cloneConfig(fresh)
    Object.assign(form, fresh)
    configLoaded.value = true
    configStale.value = false
    return true
  }).finally(() => {
    configLoading.value = false
    configPending = null
  })
  return configPending
}

const resetConfig = () => {
  if (configSnapshot.value) Object.assign(form, cloneConfig(configSnapshot.value))
}

const refresh = () => {
  if (view.value === 'logs') {
    resetPaging()
    void load()
  } else if (dirty.value && !configStale.value) {
    ElMessage.info('请先保存或撤销修改后再刷新')
  } else {
    void loadConfig()
  }
}

const addExemption = () => form.exemptions.push({ method: '*', path: '' })
const removeExemption = (index) => form.exemptions.splice(index, 1)

const saveConfig = async () => {
  if (!configLoaded.value || configStale.value || configLoading.value || saving.value) return
  configDiff.clearErrors()
  if (!Number.isInteger(form.thresholdMs) || form.thresholdMs < 1 || form.thresholdMs > 4294967295) {
    configDiff.setError('thresholdMs', '阈值须为 1 到 4294967295 毫秒')
  }
  if (form.exemptions.some((rule) => !rule.path?.startsWith('/') || /[?\r\n\t ]/.test(rule.path))) {
    configDiff.setError('exemptions', '豁免路径须以 / 开头，不包含查询参数或空格')
  }
  if (configDiff.errorKeys.value.size) {
    ElMessage.error('请修正标红的配置项')
    return
  }
  saving.value = true
  try {
    const response = await apis.updateApiAccessConfigApi(cloneConfig(form))
    if (response?.code !== 200 || !response.data) {
      configStale.value = true
      configDiff.failPending(response?.msg || '保存未确认，请刷新核对')
      return
    }
    const saved = cloneConfig(response.data)
    configSnapshot.value = cloneConfig(saved)
    Object.assign(form, saved)
    configDiff.clearErrors()
    ElMessage.success('设置已保存，后续访问使用新阈值和豁免规则')
  } catch {
    configStale.value = true
    configDiff.failPending('保存未确认，请刷新核对')
    ElMessage.error('保存未确认，请刷新核对')
  } finally {
    saving.value = false
  }
}

const exemptApis = async (records) => {
  if (!hasPermi('monitor:api_access:edit') || saving.value) return
  if ((!configLoaded.value || configStale.value) && !(await loadConfig())) return
  const additions = []
  for (const row of records) {
    const path = row.route && !row.route.includes('*') ? row.route : row.path
    if (![...form.exemptions, ...additions].some((rule) => rule.method === row.method && rule.path === path)) additions.push({ method: row.method, path })
  }
  if (form.exemptions.length + additions.length > 100) {
    ElMessage.warning(`新增 ${additions.length} 条后会超过 100 条豁免上限,请减少选择`)
    return
  }
  form.exemptions.push(...additions)
  await switchView('settings')
  ElMessage.info(`已添加 ${additions.length} 条豁免规则,保存后生效`)
}

const exemptApi = (row) => exemptApis([row])
const exemptSelection = () => exemptApis([...selection.value])

const openDetail = (row) => {
  selected.value = row
  detailVisible.value = true
}

const clearDetail = () => {
  selected.value = null
}

const onDetailVisibleChange = (visible) => {
  detailVisible.value = visible
  if (!visible) clearDetail()
}

const onDetailNavigate = (row) => {
  selected.value = row
}

const exemptFromDetail = () => {
  const target = selected.value
  if (!target) return
  detailVisible.value = false
  void exemptApi(target)
}

const copyDetail = () => copyToClipboard(JSON.stringify(selected.value, null, 2), { silent: true })

const actionHandlers = {
  detail: (row) => openDetail(row),
  exempt: (row) => exemptApi(row),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

watch(view, (value) => {
  if (value === 'settings' && !configLoaded.value) void loadConfig()
  else if (value === 'logs' && !rows.value.length) void load()
})

onMounted(() => {
  if (view.value === 'settings') void loadConfig()
  else void load()
})

onBeforeUnmount(() => {
  sequence++
})
</script>

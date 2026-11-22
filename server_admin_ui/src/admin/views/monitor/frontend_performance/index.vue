<template>
  <div class="app-container min-h-0">
    <div class="flex flex-wrap gap-1 items-center mb-3 [&>.el-button]:!ml-0">
      <el-radio-group :model-value="view" @update:model-value="switchView"><el-radio-button value="summary">页面排行</el-radio-button><el-radio-button value="trends">趋势与版本</el-radio-button><el-radio-button value="events">事件明细</el-radio-button><el-radio-button value="coverage">采集说明</el-radio-button></el-radio-group>
      <el-button icon="Refresh" :loading="loading" @click="refresh">刷新</el-button>
      <el-button v-if="hasPermi('monitor:frontend:edit')" icon="Setting" @click="openConfig">监控设置</el-button>
      <el-button @click="showAlerts">告警记录</el-button>
      <span v-if="config && !config.enabled" class="text-[var(--el-color-warning)] ml-2">性能数据接收已暂停</span>
    </div>
    <template v-if="view !== 'coverage'">
      <div class="flex flex-wrap gap-2 items-center mb-3 [&>.el-button]:!ml-0">
        <el-select v-model="filters.project" filterable allow-create default-first-option placeholder="项目" aria-label="项目" class="!field-w-40" @change="search"><el-option v-for="project in projects" :key="project.id" :value="project.id" :label="project.name" /></el-select>
        <el-select v-model="filters.app" class="!field-w-32" aria-label="应用入口" @change="search"><el-option value="" label="全部入口" /><el-option value="admin" label="管理后台" /><el-option value="client" label="用户端" /></el-select>
        <el-select v-model="filters.environment" class="!field-w-32" filterable allow-create default-first-option aria-label="环境" @change="search"><el-option value="production" label="生产环境" /><el-option value="development" label="开发环境" /><el-option value="staging" label="预发布环境" /></el-select>
        <el-select v-model="filters.metric" filterable class="!field-w-44" aria-label="性能指标" @change="search"><el-option v-for="item in metrics" :key="item.value" :value="item.value" :label="item.label" /></el-select>
        <el-select v-model="filters.hours" class="!field-w-28" aria-label="时间范围" @change="search"><el-option v-for="item in availableTimes" :key="item.value" :value="item.value" :label="item.label" /></el-select>
        <el-select v-model="filters.pageSize" clearable filterable allow-create default-first-option placeholder="全部页大小" aria-label="记录的页大小" class="!field-w-36" @change="search"><el-option :value="0" label="未指定 (0)" /><el-option v-for="size in pageSizes" :key="size" :value="size" :label="size + ' 行'" /></el-select>
        <el-input v-model="filters.route" placeholder="页面路由模板" aria-label="页面路由模板" clearable class="!field-w-56" @keyup.enter="search" />
        <el-input v-model="filters.action" placeholder="操作名称" aria-label="操作名称" clearable class="!field-w-40" @keyup.enter="search" />
        <el-input v-model="filters.release" placeholder="构建版本" aria-label="构建版本" clearable class="!field-w-40" @keyup.enter="search" />
        <el-select v-model="filters.device" clearable placeholder="全部设备" aria-label="设备" class="!field-w-28" @change="search"><el-option v-for="item in devices" :key="item.value" :value="item.value" :label="item.label" /></el-select>
        <el-select v-model="filters.browser" filterable allow-create default-first-option clearable placeholder="全部浏览器" aria-label="浏览器" class="!field-w-36" @change="search"><el-option v-for="browser in browsers" :key="browser" :value="browser" :label="browser" /></el-select>
        <el-select v-if="view === 'events'" v-model="sampleClass" class="!field-w-36" aria-label="采样类别" @change="search"><el-option value="diagnostic" label="慢事件诊断" /><el-option value="baseline" label="基础样本" /><el-option value="" label="全部样本" /></el-select>
        <el-button type="primary" icon="Search" :loading="loading" @click="search">查询</el-button><el-button icon="RefreshLeft" @click="reset">重置</el-button>
      </div>
      <el-alert v-if="error" :title="error" type="error" :closable="false" class="mb-2" />
      <el-alert v-if="view !== 'events' && summary.capabilities?.trendTruncated" title="趋势数据达到返回上限,当前图表不完整. 请缩短时段或增加入口、页大小等筛选." type="warning" :closable="false" class="mb-2" />
      <el-alert v-if="view !== 'events' && summary.capabilities?.releaseTruncated" title="版本数据达到返回上限,仅展示样本数靠前的组合. 请增加筛选后再比较版本." type="warning" :closable="false" class="mb-2" />
      <el-alert v-if="view !== 'events' && rollupFailures.length" title="部分小时聚合失败,当前统计可能不完整" type="error" :closable="false" class="mb-2"><template #default><div v-for="failure in rollupFailures" :key="failure.hour" class="break-words">{{ formatDateTime(failure.hour) }}: {{ failure.error }}</div></template></el-alert>
      <div class="flex flex-wrap gap-x-4 gap-y-1 text-sm text-t-secondary mb-2">
        <span>{{ view === 'events' ? '明细' : '基础样本聚合' }}保留 {{ view === 'events' ? 30 : 180 }} 天</span>
        <span v-if="view !== 'events'">P75 / P95 为直方图近似值,只统计基础样本</span>
        <span v-if="view === 'events'">慢事件额外保留不代表发生率</span>
        <span v-if="view !== 'events' && summary.capabilities?.pendingHours != null">待聚合小时 {{ summary.capabilities.pendingHours }}</span>
        <span v-if="lastLoaded">更新于 {{ formatDateTime(lastLoaded) }}</span>
      </div>
      <template v-if="view === 'summary'">
        <div v-if="breaches.length" class="mb-2 text-sm flex flex-wrap gap-2 items-center"><span class="text-[var(--el-color-warning)]">最近完整窗口 {{ breaches.length }} 项指标持续超标</span><el-button @click="showAlerts">查看超标项</el-button><span class="text-t-secondary">告警窗口独立于上方查询时段,沿用其他筛选条件</span></div>
        <Pagination v-model:page="summaryPage" v-model:limit="summaryLimit" :page-sizes="pageSizes" :total="summary.total" :auto-scroll="false" storage-key="monitor:frontend:summary" class="!mt-2" @pagination="paginateSummary" />
        <VirtualTable ref="summaryTable" v-loading="loading" :data="summary.rows" :height="summaryHeight" :fit="false" class="monitor-table" :default-sort="{ prop: 'p95', order: 'descending' }" @sort-change="sortSummary" @cell-click="onSummaryClick" empty-text="当前筛选暂无基础样本;可检查项目接入、采样与浏览器支持情况">
          <VirtualTableColumn label="页面 / 操作" width="310"><template #default="{ row }"><div class="flex flex-col min-w-0"><CopyText :value="row.route" nowrap /><CopyText :value="row.action" placeholder="页面级指标" class="text-t-secondary" nowrap /></div></template></VirtualTableColumn>
          <VirtualTableColumn label="入口 / 设备" width="145"><template #default="{ row }"><div>{{ appLabel(row.app) }}</div><span class="text-t-secondary">{{ deviceLabel(row.device) }} / {{ row.browser || '未提供' }}</span></template></VirtualTableColumn>
          <VirtualTableColumn label="版本" width="180"><template #default="{ row }"><CopyText :value="row.release" placeholder="未提供版本" nowrap /></template></VirtualTableColumn>
          <VirtualTableColumn prop="pageSize" label="记录页大小" width="125" sortable="custom"><template #default="{ row }"><CopyText :value="pageSizeLabel(row.pageSize)" :copy-value="row.pageSize" /></template></VirtualTableColumn>
          <VirtualTableColumn prop="count" label="基础样本" width="115" sortable="custom"><template #default="{ row }"><TableMetric :value="row.count" /></template></VirtualTableColumn>
          <VirtualTableColumn v-for="field in percentileColumns" :key="field.key" :prop="field.key" :label="field.label + unitLabel" width="135" sortable="custom"><template #default="{ row }"><CopyText :value="metricText(row[field.key], applied.metric)" :copy-value="row[field.key]" /></template></VirtualTableColumn>
          <VirtualTableColumn prop="poorCount" label="近似超标数" width="120" sortable="custom"><template #default="{ row }"><TableMetric :value="row.poorCount" /></template></VirtualTableColumn>
          <VirtualTableColumn v-if="applied.metric === 'http'" prop="errorCount" label="失败请求" width="115" sortable="custom"><template #default="{ row }"><TableMetric :value="row.errorCount" /></template></VirtualTableColumn>
          <VirtualTableColumn v-if="applied.metric === 'http'" prop="errorRate" label="失败率" width="115" sortable="custom"><template #default="{ row }"><CopyText :value="errorRateText(row.errorRate)" :copy-value="row.errorRate" /></template></VirtualTableColumn>
          <VirtualTableColumn label="操作" width="100" align="left" class-name="table-action-cell" :fixed="isMobile ? false : 'right'"><template #default><button type="button" :class="btn({ plain: true })" data-act="events">查看样本</button></template></VirtualTableColumn>
        </VirtualTable>
      </template>
      <TrendPanel v-else-if="view === 'trends'" v-loading="loading" :trend="summary.trend" :releases="summary.releases" :metric="applied.metric" />
      <template v-else-if="view === 'events'">
        <Pagination v-model:page="eventPage" v-model:limit="eventLimit" :page-sizes="pageSizes" :total="events.total" :auto-scroll="false" storage-key="monitor:frontend:events" class="!mt-2" @pagination="paginateEvents" />
        <VirtualTable ref="eventTable" v-loading="loading" :data="events.rows" :height="eventHeight" :fit="false" class="monitor-table" :default-sort="{ prop: 'value', order: 'descending' }" @sort-change="sortEvents" @cell-click="onEventClick" empty-text="此筛选范围暂无明细;不支持的指标不会记为 0">
          <VirtualTableColumn prop="occurredAt" label="发生时间" width="210" sortable="custom"><template #default="{ row }"><CopyText :value="formatDateTime(row.occurredAt)" /></template></VirtualTableColumn>
          <VirtualTableColumn label="页面 / 操作" width="300"><template #default="{ row }"><div class="flex flex-col min-w-0"><CopyText :value="row.route" nowrap /><CopyText :value="row.action" placeholder="页面级指标" class="text-t-secondary" nowrap /></div></template></VirtualTableColumn>
          <VirtualTableColumn prop="value" :label="'数值' + unitLabel" width="150" sortable="custom"><template #default="{ row }"><CopyText :value="metricText(row.value, row.metric)" :copy-value="row.value" /></template></VirtualTableColumn>
          <VirtualTableColumn label="入口 / 采样" width="155"><template #default="{ row }"><div>{{ appLabel(row.app) }}</div><span class="text-t-secondary">{{ row.sampleClass === 'baseline' ? '基础样本' : '额外诊断' }} / {{ samplingText(row) }}</span></template></VirtualTableColumn>
          <VirtualTableColumn label="设备 / 浏览器" width="145"><template #default="{ row }">{{ deviceLabel(row.device) }} / {{ row.browser || '未提供' }}</template></VirtualTableColumn>
          <VirtualTableColumn label="版本" width="175"><template #default="{ row }"><CopyText :value="row.release" placeholder="未提供版本" nowrap /></template></VirtualTableColumn>
          <VirtualTableColumn label="记录页大小" width="115"><template #default="{ row }"><CopyText :value="pageSizeLabel(row.pageSize)" :copy-value="row.pageSize" /></template></VirtualTableColumn>
          <VirtualTableColumn label="操作" width="85" align="left" class-name="table-action-cell" :fixed="isMobile ? false : 'right'"><template #default><button type="button" :class="btn({ plain: true })" data-act="detail">详情</button></template></VirtualTableColumn>
        </VirtualTable>
      </template>
    </template>
    <div v-else class="max-w-4xl leading-relaxed space-y-3">
      <p>管理端默认全量采集基础指标,用户端默认按会话采样 10%. 开发环境独立展示. 慢事件有单独限额,不混入百分位和发生率统计. 本系统不录制会话回放.</p>
      <p>INP 测量交互到下一次画面更新,不能代表接口和业务执行完成. 页面就绪和业务操作计时需要在内容更新完成后显式结束. HTTP 明细需结合阶段区分完整响应、流式响应头、取消或失败.</p>
      <p>LCP、INP、CLS 按文档导航生命周期采集,归属首次进入的页面,页大小记为未指定 (0). 它们不是每个 SPA 子路由各自独立的指标. SPA 切页请看页面就绪、业务操作、长任务和慢动画帧,这些按实际发生的路由与页大小分析.</p>
      <p>HTTP 失败率只统计基础样本中的完整请求,失败包含网络失败、超时、HTTP 错误和业务错误. 用户主动取消和流式响应头计时归为诊断,不纳入基础失败率. 非 HTTP 指标不显示失败率,缺失数据不按 0 计算.</p>
      <p>长任务和慢动画帧仅在浏览器支持对应 Performance API 时采集. 没有数据可能是无交互、不支持、未被抽样或未上报,不表示耗时为 0. 每条事件详情保留浏览器报告的能力列表.</p>
      <p>性能明细保留 30 天,小时聚合保留 180 天. 聚合先去重,再合并直方图计算百分位,不平均百分位. 使用 1% 对数桶,接近阈值时请回查明细. 耗时桶上界偏差不超过 0.01 * (原值 + 1 ms),CLS 不超过 0.01 * (原值 + 0.001),估计值均受实际最大值约束. 当前小时聚合会短暂滞后,超标数同样为近似值.</p>
      <p>路由、版本、设备和分页大小适合解释性能变化. 组件数和 DOM 数量仅为线索,优化验收还要比较真实操作耗时. 浏览器主线程已经卡死时无法实时上报,记录可能在恢复后才出现.</p>
      <p v-if="summary.capabilities">当前查询来源: 小时基础样本聚合; 按 UTC 小时桶筛选.<span v-if="summary.capabilities.pendingHours != null"> 待处理小时 {{ summary.capabilities.pendingHours }}.</span><span v-if="summary.capabilities.aggregationIntervalSeconds != null"> 后台每 {{ summary.capabilities.aggregationIntervalSeconds }} 秒处理,积压时延迟增加.</span></p>
    </div>
    <ConfigDialog v-model="configVisible" @saved="configSaved" />
    <el-dialog v-model="detailVisible" :title="alertsVisible ? '性能告警记录' : '性能事件详情'" width="min(1000px, 96vw)" class="dialog-tall" append-to-body destroy-on-close>
      <div class="md:h-[60vh] md:overflow-y-auto">
        <template v-if="alertsVisible">
          <Pagination v-model:page="alertPage" v-model:limit="alertLimit" :page-sizes="pageSizes" :total="alertTotal" storage-key="monitor:frontend:alerts" :auto-scroll="false" @pagination="paginateAlerts" />
          <p class="mt-0 text-t-secondary">按当前项目、入口和环境查询，每项保留最近的持续超标或恢复状态，按更新时间从新到旧排列。已恢复记录保留 30 天，不发送外部通知。</p>
          <div class="flex flex-wrap gap-1 items-center mb-2 [&>.el-button]:!ml-0">
            <el-select v-model="alertState" placeholder="全部状态" aria-label="告警状态" class="!field-w-36" @change="filterAlerts"><el-option value="" label="全部状态" /><el-option value="breach" label="持续超标" /><el-option value="healthy" label="已恢复" /></el-select>
            <el-button icon="Refresh" :loading="alertsLoading" @click="loadAlerts">刷新记录</el-button>
          </div>
          <el-alert v-if="alertError" :title="alertError" type="error" :closable="false" class="mb-2" />
          <VirtualTable v-loading="alertsLoading" :data="alertRows" max-height="430" :fit="false" empty-text="当前筛选暂无告警记录">
            <VirtualTableColumn label="页面 / 操作" width="260"><template #default="{ row }"><CopyText :value="row.route" nowrap /><div><CopyText :value="row.action" nowrap /></div></template></VirtualTableColumn>
            <VirtualTableColumn label="入口 / 页大小" width="145"><template #default="{ row }"><div>{{ appLabel(row.app) }}</div><CopyText :value="pageSizeLabel(row.pageSize)" :copy-value="row.pageSize" /></template></VirtualTableColumn>
            <VirtualTableColumn label="指标" width="140"><template #default="{ row }">{{ metricLabel(row.metric) }}</template></VirtualTableColumn>
            <VirtualTableColumn label="状态" width="90"><template #default="{ row }">{{ row.state === 'breach' ? '持续超标' : '已恢复' }}</template></VirtualTableColumn>
            <VirtualTableColumn label="样本数" width="110"><template #default="{ row }"><TableMetric :value="row.count" /></template></VirtualTableColumn>
            <VirtualTableColumn label="P75 / 阈值" width="210"><template #default="{ row }"><CopyText :value="metricText(row.p75, row.metric)" :copy-value="row.p75" /> / <CopyText :value="metricText(row.threshold, row.metric)" :copy-value="row.threshold" /></template></VirtualTableColumn>
            <VirtualTableColumn label="最近更新" width="210"><template #default="{ row }"><CopyText :value="formatDateTime(row.updatedAt)" /></template></VirtualTableColumn>
            <VirtualTableColumn label="窗口结束" width="210"><template #default="{ row }"><CopyText :value="formatDateTime(row.windowEnd)" /></template></VirtualTableColumn>
          </VirtualTable>
        </template>
        <template v-else-if="selected"><div class="flex justify-end mb-2"><el-button icon="CopyDocument" @click="copyDetail">复制完整详情</el-button></div><dl class="grid grid-cols-[120px_1fr] gap-2 m-0"><template v-for="field in detailFields" :key="field.key"><dt class="text-t-secondary">{{ field.label }}</dt><dd class="m-0 min-w-0"><CopyText :value="detailValue(field.key)" :copy-value="typeof selected[field.key] === 'number' ? selected[field.key] : undefined" class="whitespace-pre-wrap" /></dd></template></dl></template>
      </div>
    </el-dialog>
  </div>
</template>

<script setup>
import { computed, onActivated, onBeforeUnmount, onDeactivated, onMounted, ref, watch } from 'vue'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { useMobile } from './layout.js'
import { checkPermi } from '@/admin/libs/permission.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import { copyToClipboard } from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { beginFrontendAction, captureFrontendContext, markFrontendRouteReady } from '@/shared/libs/frontend_observability.js'
import CopyText from '@/admin/components/CopyText/index.vue'
import TableMetric from '@/admin/components/table_metric/index.vue'
import Pagination from '@/admin/components/Pagination/index.vue'
import ConfigDialog from './config_dialog.vue'
import TrendPanel from './trend_panel.vue'
import { getFrontendConfig, getFrontendSummary, getFrontendEvents, getFrontendAlerts } from './http_api.js'
import { metrics, devices, times, defaultFilters, metricLabel, metricUnit, metricText, appLabel, deviceLabel, pageSizeLabel, errorRateText, parsePageSizeFilter } from './model.js'

const { isMobile } = useMobile()
const hasPermi = value => checkPermi([value])
const appStore = useAppStore()
const { btn } = useTablePopper(computed(() => appStore.size))
const view = ref('summary')
const filters = ref(defaultFilters())
const applied = ref(defaultFilters())
const config = ref(null)
const configVisible = ref(false)
const summary = ref({ rows: [], total: 0, trend: [], releases: [], alerts: [], capabilities: null })
const events = ref({ rows: [], total: 0 })
const breaches = computed(() => summary.value.alerts.filter((row) => row.state === 'breach'))
const alertRows = ref([])
const alertPage = ref(1)
const alertLimit = ref(pagePref.initPageSize('monitor:frontend:alerts', 30))
const alertTotal = ref(0)
const alertsLoading = ref(false)
const alertState = ref('')
const alertError = ref('')
let alertGeneration = 0
let previousAlertLimit = alertLimit.value
const rollupFailures = computed(() => summary.value.capabilities?.rollupErrors ?? [])
const summaryPage = ref(1)
const eventPage = ref(1)
const summaryLimit = ref(pagePref.initPageSize('monitor:frontend:summary', 30))
const eventLimit = ref(pagePref.initPageSize('monitor:frontend:events', 30))
const summarySort = ref({ sort: 'p95', order: 'desc' })
const eventSort = ref({ sort: 'value', order: 'desc' })
const sampleClass = ref('diagnostic')
const appliedSample = ref('diagnostic')
const loading = ref(false)
const error = ref('')
const lastLoaded = ref(null)
const summaryTable = ref(null)
const eventTable = ref(null)
const summaryHeight = useTableMaxHeight(summaryTable, 90, true)
const eventHeight = useTableMaxHeight(eventTable, 90, true)
const pageSizes = pagePref.pageSizes
const projects = computed(() => config.value?.projects ?? [{ id: 'qadmin', name: 'qadmin' }])
const availableTimes = computed(() => times.filter((item) => view.value !== 'events' || item.value <= 720))
const unitLabel = computed(() => metricUnit(applied.value.metric) ? ` (${metricUnit(applied.value.metric)})` : '')
const percentileColumns = [{ key: 'p75', label: 'P75' }, { key: 'p95', label: 'P95' }, { key: 'max', label: '最大值' }]
const browsers = ['Chrome', 'Edge', 'Firefox', 'Safari', 'Opera', 'Other']
const selected = ref(null)
const detailVisible = ref(false)
const alertsVisible = ref(false)
const detailFields = [
  { key: 'metric', label: '指标' }, { key: 'value', label: '数值' }, { key: 'occurredAt', label: '发生时间' }, { key: 'updatedAt', label: '最近更新' },
  { key: 'project', label: '项目' }, { key: 'app', label: '应用入口' }, { key: 'environment', label: '环境' }, { key: 'route', label: '页面模板' },
  { key: 'action', label: '操作' }, { key: 'release', label: '构建版本' }, { key: 'device', label: '设备' }, { key: 'browser', label: '浏览器' },
  { key: 'sampleClass', label: '样本类别' }, { key: 'sampleRate', label: '基础采样率' }, { key: 'pageSize', label: '记录的页大小' }, { key: 'status', label: 'HTTP 状态' },
  { key: 'requestId', label: '请求关联 ID' }, { key: 'traceId', label: '后端 Trace' }, { key: 'sessionId', label: '会话 ID' }, { key: 'id', label: '事件 ID' },
  { key: 'durationParts', label: '阶段耗时(ms)' }, { key: 'attribution', label: '归因信息' }, { key: 'capabilities', label: '浏览器采集能力' },
]
let generation = 0
let alive = true
let reactivated = false
let previousSummaryLimit = summaryLimit.value
let previousEventLimit = eventLimit.value
const paginateSummary = () => { if (previousSummaryLimit !== summaryLimit.value) summaryPage.value = 1; previousSummaryLimit = summaryLimit.value; return loadSummary() }
const paginateEvents = () => { if (previousEventLimit !== eventLimit.value) eventPage.value = 1; previousEventLimit = eventLimit.value; return loadEvents() }
const loadSummary = async () => {
  const token = ++generation
  const context = { ...captureFrontendContext(), pageSize: summaryLimit.value }
  const measurement = beginFrontendAction('frontend_performance.summary', context)
  loading.value = true
  error.value = ''
  const response = await getFrontendSummary({ ...applied.value, ...summarySort.value, page: summaryPage.value, limit: summaryLimit.value })
  if (token !== generation || !alive) { measurement.cancel(); return }
  loading.value = false
  if (response?.code !== 200 || !response.data) { measurement.cancel(); error.value = response?.msg || '性能聚合读取失败,请重试'; return }
  summary.value = response.data
  lastLoaded.value = Date.now()
  await measurement.end()
  if (token === generation && alive) void markFrontendRouteReady(context)
}
const loadEvents = async () => {
  const token = ++generation
  const context = { ...captureFrontendContext(), pageSize: eventLimit.value }
  const measurement = beginFrontendAction('frontend_performance.events', context)
  loading.value = true
  error.value = ''
  const response = await getFrontendEvents({ ...applied.value, sampleClass: appliedSample.value, ...eventSort.value, page: eventPage.value, limit: eventLimit.value })
  if (token !== generation || !alive) { measurement.cancel(); return }
  loading.value = false
  if (response?.code !== 200 || !response.data) { measurement.cancel(); error.value = response?.msg || '事件明细读取失败,请重试'; return }
  events.value = response.data
  lastLoaded.value = Date.now()
  await measurement.end()
  if (token === generation && alive) void markFrontendRouteReady(context)
}
const refresh = () => view.value === 'events' ? loadEvents() : loadSummary()
const search = () => {
  let pageSize
  try { pageSize = parsePageSizeFilter(filters.value.pageSize) }
  catch (failure) { error.value = failure.message; return }
  applied.value = { ...filters.value, pageSize }
  appliedSample.value = sampleClass.value
  summaryPage.value = eventPage.value = 1
  summary.value = { rows: [], total: 0, trend: [], releases: [], alerts: [], capabilities: null }
  events.value = { rows: [], total: 0 }
  lastLoaded.value = null
  return refresh()
}
const reset = () => { filters.value = defaultFilters(); sampleClass.value = 'diagnostic'; return search() }
const switchView = (next) => {
  view.value = next
  if (next === 'coverage') { generation++; loading.value = false; return }
  if (next === 'events' && filters.value.hours > 720) filters.value.hours = 720
  return search()
}
const sortSummary = ({ prop, order }) => { summarySort.value = order ? { sort: prop, order: order === 'ascending' ? 'asc' : 'desc' } : { sort: 'p95', order: 'desc' }; summaryPage.value = 1; return loadSummary() }
const sortEvents = ({ prop, order }) => { eventSort.value = order ? { sort: prop, order: order === 'ascending' ? 'asc' : 'desc' } : { sort: 'value', order: 'desc' }; eventPage.value = 1; return loadEvents() }
const onSummaryClick = (row, _column, _cell, event) => {
  if (!event.target.closest('[data-act="events"]')) return
  filters.value = { ...applied.value, app: row.app, route: row.route, action: row.action, metric: row.metric, release: row.release, device: row.device, browser: row.browser, pageSize: row.pageSize, hours: Math.min(720, applied.value.hours) }
  sampleClass.value = 'baseline'
  return switchView('events')
}
const onEventClick = (row, _column, _cell, event) => {
  if (!event.target.closest('[data-act="detail"]')) return
  selected.value = row
  alertsVisible.value = false
  detailVisible.value = true
}
const samplingText = (row) => row.sampleRate == null ? '未提供' : `${Math.round(row.sampleRate * 10000) / 100}%`
const detailValue = (key) => {
  const row = selected.value
  const value = row?.[key]
  if (value == null) return ''
  if (key === 'metric') return metricLabel(value)
  if (key === 'value') return metricText(value, row.metric)
  if (key === 'app') return appLabel(value)
  if (key === 'device') return deviceLabel(value)
  if (key === 'pageSize') return pageSizeLabel(value)
  if (key === 'project') return projects.value.find((project) => project.id === value)?.name || value
  if (key === 'sampleClass') return value === 'baseline' ? '基础样本' : '额外诊断'
  if (key === 'sampleRate') return samplingText(row)
  if (key === 'occurredAt' || key === 'updatedAt') return formatDateTime(value)
  if (key === 'capabilities') return value.length ? value.join(', ') : '未提供能力信息'
  return typeof value === 'object' ? JSON.stringify(value, null, 2) : value
}
const copyDetail = () => copyToClipboard(JSON.stringify(selected.value, null, 2))
const loadAlerts = async () => {
  const token = ++alertGeneration
  alertsLoading.value = true
  alertError.value = ''
  const response = await getFrontendAlerts({ project: applied.value.project, app: applied.value.app, environment: applied.value.environment, state: alertState.value, page: alertPage.value, limit: alertLimit.value })
  if (token !== alertGeneration || !alive || !detailVisible.value) return
  alertsLoading.value = false
  if (response?.code !== 200 || !response.data) { alertRows.value = []; alertTotal.value = 0; alertError.value = response?.msg || '告警记录读取失败，请重试'; return }
  alertRows.value = response.data.rows
  alertTotal.value = response.data.total
}
const filterAlerts = () => { alertPage.value = 1; return loadAlerts() }
const paginateAlerts = () => { if (previousAlertLimit !== alertLimit.value) alertPage.value = 1; previousAlertLimit = alertLimit.value; return loadAlerts() }
const showAlerts = () => { alertsVisible.value = true; detailVisible.value = true; return filterAlerts() }
watch(detailVisible, (visible) => { if (!visible) { alertGeneration++; alertsLoading.value = false } })
const openConfig = () => { configVisible.value = true }
const configSaved = (value) => { config.value = value; if (view.value !== 'coverage') void refresh() }
onMounted(async () => {
  void loadSummary()
  const response = await getFrontendConfig()
  if (alive && response?.code === 200 && response.data) config.value = response.data
})
onBeforeUnmount(() => { alive = false; generation++; alertGeneration++ })
onDeactivated(() => { generation++; alertGeneration++; loading.value = false; alertsLoading.value = false; detailVisible.value = false; reactivated = true })
onActivated(() => { if (reactivated) { reactivated = false; if (view.value !== 'coverage') void refresh() } })
</script>

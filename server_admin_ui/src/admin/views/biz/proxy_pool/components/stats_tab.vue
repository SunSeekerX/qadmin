<template>
  <div>
    <!-- 工具栏 -->
    <div class="mb-4 flex flex-wrap items-center gap-2">
      <span class="text-sm text-t-secondary">时间范围:</span>
      <el-radio-group v-model="timeRange" size="small" @change="loadAll()">
        <el-radio-button value="1h">1小时</el-radio-button>
        <el-radio-button value="6h">6小时</el-radio-button>
        <el-radio-button value="24h">24小时</el-radio-button>
        <el-radio-button value="7d">7天</el-radio-button>
      </el-radio-group>
      <el-divider direction="vertical" />
      <span class="text-sm text-t-secondary">自动刷新</span>
      <el-switch v-model="autoRefresh" @change="toggleAutoRefresh" />
      <el-button size="small" :icon="Refresh" :loading="loading" @click="loadAll()">刷新</el-button>
      <el-button type="primary" @click="handleCheckAll" :loading="checkingAll" v-if="hasPermiOr(['biz:proxy:edit'])">触发全量健康检查</el-button>
    </div>

    <!-- 路由表状态 -->
    <div class="bg-t-surface border rounded-lg p-4 mb-6">
      <div class="flex items-center justify-between mb-4">
        <h3 class="text-lg font-medium">路由表状态</h3>
        <el-button size="small" @click="loadRouteStats()" :loading="routeStatsLoading">刷新</el-button>
      </div>
      <div v-if="routeStats" class="grid grid-cols-2 sm:grid-cols-5 gap-4">
        <div>
          <div class="text-sm text-t-secondary">Worker</div>
          <div class="text-xl font-bold font-mono cursor-pointer" @click="copy(routeStats.workerId)" title="点击复制">{{ routeStats.workerId }}</div>
        </div>
        <div>
          <div class="text-sm text-t-secondary">版本号</div>
          <div class="text-xl font-bold">{{ routeStats.version }}</div>
        </div>
        <div>
          <div class="text-sm text-t-secondary">路由条目</div>
          <div class="text-xl font-bold">{{ routeStats.routeTableSize }}</div>
        </div>
        <div>
          <div class="text-sm text-t-secondary">Fallback 条目</div>
          <div class="text-xl font-bold">{{ routeStats.fallbackTableSize }}</div>
        </div>
        <div>
          <div class="text-sm text-t-secondary">运行态数量</div>
          <div class="text-xl font-bold">{{ routeStats.proxyStatesSize }}</div>
        </div>
      </div>
      <el-alert v-else-if="routeStatsUnavailable" type="warning" :closable="false" title="路由表状态暂不可用（运行态快照获取失败）" />
      <div v-if="routeStats?.contextKeys?.length" class="mt-3">
        <span class="text-sm text-t-secondary mr-2">已知 Context:</span>
        <el-tag v-for="ctx in routeStats.contextKeys" :key="ctx" size="small" class="mr-1 cursor-pointer" @click="copy(ctx)" title="点击复制">{{ ctx }}</el-tag>
      </div>
    </div>

    <!-- 统计服务不可用提示（ClickHouse 不可用等）：覆盖下方 CH 派生统计区，避免显示旧数据/伪装空数据 -->
    <el-alert
      v-if="store.dashboardUnavailable"
      title="统计服务暂不可用（ClickHouse）"
      description="请求统计与图表数据当前无法获取，路由表状态与健康概览不受影响"
      type="warning"
      show-icon
      :closable="false"
      class="mb-6"
    />

    <!-- 健康状态概览 -->
    <div class="grid grid-cols-2 sm:grid-cols-4 gap-4 mb-6">
      <div class="bg-green-50 border border-green-200 rounded-lg p-4 text-center">
        <div class="text-3xl font-bold text-green-600">{{ store.summaryStats.healthy }}</div>
        <div class="text-sm text-green-700">健康代理</div>
      </div>
      <div class="bg-red-50 border border-red-200 rounded-lg p-4 text-center">
        <div class="text-3xl font-bold text-red-600">{{ store.summaryStats.unhealthy }}</div>
        <div class="text-sm text-red-700">异常代理</div>
      </div>
      <div class="bg-t-surface-alt border border-[var(--t-border)] rounded-lg p-4 text-center">
        <div class="text-3xl font-bold text-t-secondary">{{ store.summaryStats.disabled }}</div>
        <div class="text-sm text-t">禁用代理</div>
      </div>
      <div class="bg-blue-50 border border-blue-200 rounded-lg p-4 text-center">
        <div class="text-3xl font-bold text-blue-600">{{ chSummary.successRate }}</div>
        <div class="text-sm text-blue-700">成功率</div>
      </div>
    </div>

    <!-- 请求统计（CH 派生，不可用时隐藏） -->
    <div v-if="!store.dashboardUnavailable" class="bg-t-surface border rounded-lg p-4 mb-6">
      <h3 class="text-lg font-medium mb-4">请求统计</h3>
      <div class="grid grid-cols-2 sm:grid-cols-4 gap-4">
        <div>
          <div class="text-sm text-t-secondary">总请求数</div>
          <div class="text-xl font-bold">{{ formatNumber(chSummary.total) }}</div>
        </div>
        <div>
          <div class="text-sm text-t-secondary">成功请求</div>
          <div class="text-xl font-bold text-green-600">{{ formatNumber(chSummary.success) }}</div>
        </div>
        <div>
          <div class="text-sm text-t-secondary">失败请求</div>
          <div class="text-xl font-bold text-red-600">{{ formatNumber(chSummary.total - chSummary.success) }}</div>
        </div>
        <div>
          <div class="text-sm text-t-secondary">平均延迟</div>
          <div class="text-xl font-bold text-blue-600">{{ formatLatency(chSummary.avgLatency) }}</div>
        </div>
      </div>
    </div>

    <!-- 图表: 延迟趋势 + 流量分布（CH 派生，不可用时隐藏） -->
    <div v-if="!store.dashboardUnavailable" class="grid grid-cols-1 lg:grid-cols-2 gap-6 mb-6">
      <div class="bg-t-surface border rounded-lg p-4">
        <h3 class="text-lg font-medium mb-2">延迟趋势</h3>
        <div ref="latencyTrendRef" class="h-64" />
      </div>
      <div class="bg-t-surface border rounded-lg p-4">
        <h3 class="text-lg font-medium mb-2">流量分布</h3>
        <div ref="trafficDistRef" class="h-64" />
      </div>
    </div>

    <!-- 图表: 错误分类（CH 派生，不可用时隐藏） -->
    <div v-if="!store.dashboardUnavailable" class="grid grid-cols-1 lg:grid-cols-2 gap-6">
      <div class="bg-t-surface border rounded-lg p-4">
        <h3 class="text-lg font-medium mb-2">错误分类 (按代理)</h3>
        <div ref="errorByProxyRef" class="h-64" />
      </div>
      <div class="bg-t-surface border rounded-lg p-4">
        <h3 class="text-lg font-medium mb-2">错误分类 (按 Context)</h3>
        <div ref="errorByContextRef" class="h-64" />
      </div>
    </div>
  </div>
</template>

<script setup>
import { ref, computed, onMounted, onBeforeUnmount, watch, nextTick } from 'vue'
import { Refresh } from '@element-plus/icons-vue'
import { ElMessage } from 'element-plus'

import { echarts, chartDarkMode, getChartColors } from '@/shared/libs/echarts.js'
import { formatDateTimeShort } from '@/shared/libs/lib.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import * as httpApis from '../http_api.js'
import { useProxyPoolStore } from '../store.js'
import { formatLatency, formatNumber, ErrorTypeMap } from '../tools.js'
import { copy } from '../tools.js'

// active: 本 tab 是否为当前激活页（父 index.vue 用 v-show 保活，隐藏时不应继续轮询）
const props = defineProps({ active: { type: Boolean, default: true } })

const store = useProxyPoolStore()
const timeRange = ref('1h')
const loading = ref(false)
const checkingAll = ref(false)
const autoRefresh = ref(false)
let autoRefreshTimer = null

const routeStats = ref(null)
const routeStatsLoading = ref(false)
const routeStatsUnavailable = ref(false)

const chSummary = computed(() => {
  const s = store.dashboardData?.summary
  if (!s) return { total: 0, success: 0, avgLatency: 0, successRate: '-' }
  const total = Number(s.total)
  const success = Number(s.success)
  const rate = total > 0 ? ((success / total) * 100).toFixed(1) + '%' : '-'
  return { total, success, avgLatency: Math.round(Number(s.avg_latency)), successRate: rate }
})

// 图表 ref
const latencyTrendRef = ref(null)
const trafficDistRef = ref(null)
const errorByProxyRef = ref(null)
const errorByContextRef = ref(null)
let latencyTrendChart = null
let trafficDistChart = null
let errorByProxyChart = null
let errorByContextChart = null

const loadRouteStats = async (silent) => {
  routeStatsLoading.value = true
  const res = await httpApis.getRouteStatsApi(silent)
  routeStatsLoading.value = false
  // 运行态快照获取失败：清空 + 标记不可用，不保留旧 snapshot 伪装成功
  if (res.code === 200) {
    routeStats.value = res.data
    routeStatsUnavailable.value = false
  } else {
    routeStats.value = null
    routeStatsUnavailable.value = true
  }
}

const disposeCharts = () => {
  latencyTrendChart?.dispose(); latencyTrendChart = null
  trafficDistChart?.dispose(); trafficDistChart = null
  errorByProxyChart?.dispose(); errorByProxyChart = null
  errorByContextChart?.dispose(); errorByContextChart = null
}

// silent=true 用于自动刷新轮询：失败只 reject 不弹 toast（统计页已有不可用状态提示）
const loadAll = async (silent) => {
  loading.value = true
  await Promise.all([store.fetchDashboard(timeRange.value, silent), loadRouteStats(silent), store.refreshInit(silent)])
  loading.value = false
  // 不可用时图表区被 v-if 移除，需销毁旧实例避免恢复后引用已脱离的 DOM
  if (store.dashboardUnavailable) { disposeCharts(); return }
  await nextTick()
  renderAllCharts()
}

const startAutoRefresh = () => {
  if (autoRefreshTimer) return
  autoRefreshTimer = setInterval(() => loadAll(true), 30_000)
}

const stopAutoRefresh = () => {
  if (autoRefreshTimer) { clearInterval(autoRefreshTimer); autoRefreshTimer = null }
}

const toggleAutoRefresh = (val) => {
  // 仅当本 tab 激活时才真正启动轮询；切走时由 active watcher 停止
  if (val && props.active) startAutoRefresh()
  else stopAutoRefresh()
}

const handleCheckAll = async () => {
  checkingAll.value = true
  const res = await httpApis.checkAllProxiesHealthApi()
  checkingAll.value = false
  if (res.code !== 200) return
  if (res.data?.started === false) { ElMessage.warning(res.data.message); return }
  ElMessage.success('健康检查完成')
  await store.refreshInit()
}

// ========== 图表渲染 ==========

const renderAllCharts = () => {
  renderLatencyTrend()
  renderTrafficDist()
  renderErrorByProxy()
  renderErrorByContext()
}

const renderLatencyTrend = () => {
  if (!latencyTrendRef.value) return
  const { textColor, gridColor, tooltipBg, tooltipText } = getChartColors()
  if (!latencyTrendChart) latencyTrendChart = echarts.init(latencyTrendRef.value)
  const data = store.dashboardData?.latencyTrend ?? []
  if (!data.length) { latencyTrendChart.setOption({ title: { text: '暂无数据', left: 'center', top: 'center', textStyle: { color: textColor, fontSize: 14 } }, series: [] }); return }
  const fmt = (m) => { const s = formatDateTimeShort(m); return timeRange.value === '7d' ? s.slice(5, 13) : timeRange.value === '24h' ? s.slice(5, 16) : s.slice(11, 16) }
  const times = data.map(d => fmt(d.minute))
  latencyTrendChart.setOption({
    tooltip: { trigger: 'axis', backgroundColor: tooltipBg, textStyle: { color: tooltipText, fontSize: 14 } },
    legend: { data: ['平均', 'P95', 'P99', '请求数'], textStyle: { color: textColor, fontSize: 14 }, top: 0 },
    grid: { left: 50, right: 50, top: 35, bottom: 25 },
    xAxis: { type: 'category', data: times, axisLabel: { color: textColor, fontSize: 14 }, axisLine: { lineStyle: { color: gridColor } } },
    yAxis: [
      { type: 'value', name: 'ms', position: 'left', axisLabel: { color: textColor, fontSize: 14 }, splitLine: { lineStyle: { color: gridColor } } },
      { type: 'value', name: '请求', position: 'right', axisLabel: { color: textColor, fontSize: 14 }, splitLine: { show: false } },
    ],
    series: [
      { name: '平均', type: 'line', data: data.map(d => Math.round(Number(d.avg_latency))), smooth: true, lineStyle: { width: 2 } },
      { name: 'P95', type: 'line', data: data.map(d => Math.round(Number(d.p95))), smooth: true, lineStyle: { width: 1, type: 'dashed' } },
      { name: 'P99', type: 'line', data: data.map(d => Math.round(Number(d.p99))), smooth: true, lineStyle: { width: 1, type: 'dotted' } },
      { name: '请求数', type: 'line', yAxisIndex: 1, data: data.map(d => Number(d.requests)), smooth: true, lineStyle: { width: 1 }, areaStyle: { opacity: 0.1 } },
    ],
  }, true)
}

const renderTrafficDist = () => {
  if (!trafficDistRef.value) return
  const { textColor, tooltipBg, tooltipText } = getChartColors()
  if (!trafficDistChart) trafficDistChart = echarts.init(trafficDistRef.value)
  const data = store.dashboardData?.trafficDist ?? []
  if (!data.length) { trafficDistChart.setOption({ title: { text: '暂无数据', left: 'center', top: 'center', textStyle: { color: textColor, fontSize: 14 } }, series: [] }); return }
  const proxyNameMap = new Map(store.proxies.map(p => [String(p.id), p.name]))
  trafficDistChart.setOption({
    tooltip: { trigger: 'item', formatter: '{b}: {c} ({d}%)', backgroundColor: tooltipBg, textStyle: { color: tooltipText, fontSize: 14 } },
    legend: { type: 'scroll', orient: 'vertical', right: 10, top: 20, textStyle: { color: textColor, fontSize: 14 } },
    series: [{
      type: 'pie', radius: ['40%', '70%'], center: ['40%', '50%'],
      data: data.map(d => ({ name: proxyNameMap.get(String(d.proxy_id)) || `#${d.proxy_id}`, value: Number(d.requests) })),
      label: { color: textColor, fontSize: 14 },
      emphasis: { itemStyle: { shadowBlur: 10 } },
    }],
  }, true)
}

const buildErrorChart = (chartRef, chartInstance, rawData, groupField) => {
  const { textColor, gridColor, tooltipBg, tooltipText } = getChartColors()
  if (!chartRef.value) return chartInstance
  if (!chartInstance) chartInstance = echarts.init(chartRef.value)
  if (!rawData?.length) { chartInstance.setOption({ title: { text: '暂无数据', left: 'center', top: 'center', textStyle: { color: textColor, fontSize: 14 } }, series: [] }); return chartInstance }
  const grouped = new Map()
  for (const row of rawData) {
    const key = String(row[groupField])
    if (!grouped.has(key)) grouped.set(key, { timeout: 0, '429': 0, '5xx': 0, connect: 0, other: 0 })
    const g = grouped.get(key)
    const et = row.error_type
    if (g[et] !== undefined) g[et] += Number(row.cnt)
  }
  const categories = Array.from(grouped.keys())
  const proxyNameMap = new Map(store.proxies.map(p => [String(p.id), p.name]))
  const labels = groupField === 'proxy_id' ? categories.map(c => proxyNameMap.get(c) || `#${c}`) : categories
  const errorTypes = Object.keys(ErrorTypeMap)
  chartInstance.setOption({
    tooltip: { trigger: 'axis', axisPointer: { type: 'shadow' }, backgroundColor: tooltipBg, textStyle: { color: tooltipText, fontSize: 14 } },
    legend: { data: errorTypes.map(t => ErrorTypeMap[t].label), textStyle: { color: textColor, fontSize: 14 }, top: 0 },
    grid: { left: 80, right: 20, top: 35, bottom: 25 },
    xAxis: { type: 'value', axisLabel: { color: textColor, fontSize: 14 }, splitLine: { lineStyle: { color: gridColor } } },
    yAxis: { type: 'category', data: labels, axisLabel: { color: textColor, fontSize: 14 } },
    series: errorTypes.map(et => ({
      name: ErrorTypeMap[et].label, type: 'bar', stack: 'error',
      data: categories.map(c => grouped.get(c)?.[et] ?? 0),
      itemStyle: { color: ErrorTypeMap[et].color },
    })),
  }, true)
  return chartInstance
}

const renderErrorByProxy = () => {
  errorByProxyChart = buildErrorChart(errorByProxyRef, errorByProxyChart, store.dashboardData?.errorStats?.byProxy, 'proxy_id')
}

const renderErrorByContext = () => {
  errorByContextChart = buildErrorChart(errorByContextRef, errorByContextChart, store.dashboardData?.errorStats?.byContext, 'context_key')
}

const handleResize = () => {
  latencyTrendChart?.resize()
  trafficDistChart?.resize()
  errorByProxyChart?.resize()
  errorByContextChart?.resize()
}

watch(chartDarkMode, () => {
  disposeCharts()
  if (!store.dashboardUnavailable) nextTick(renderAllCharts)
})

// tab 激活联动：激活时（且开启了自动刷新）启动轮询并立即刷新一次，切走时停止轮询，避免隐藏页后台轮询
watch(() => props.active, (active) => {
  if (active) {
    if (autoRefresh.value) startAutoRefresh()
    loadAll()
  } else {
    stopAutoRefresh()
  }
})

onMounted(() => {
  loadAll()
  if (autoRefresh.value && props.active) startAutoRefresh()
  window.addEventListener('resize', handleResize)
})

onBeforeUnmount(() => {
  window.removeEventListener('resize', handleResize)
  disposeCharts()
  stopAutoRefresh()
})
</script>

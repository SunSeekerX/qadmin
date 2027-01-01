<template>
  <el-dialog v-model="visible" :title="`代理统计 - ${proxyName}`" width="min(900px, 95vw)" destroy-on-close>
    <div class="mb-4 flex items-center gap-2">
      <span class="text-sm text-t-secondary">时间范围:</span>
      <el-radio-group v-model="timeRange" @change="loadProxyStats">
        <el-radio-button value="1h">1小时</el-radio-button>
        <el-radio-button value="6h">6小时</el-radio-button>
        <el-radio-button value="24h">24小时</el-radio-button>
        <el-radio-button value="7d">7天</el-radio-button>
      </el-radio-group>
      <el-button :icon="Refresh" :loading="loading" @click="loadProxyStats">刷新</el-button>
    </div>
    <!-- 统计不可用提示（ClickHouse 不可用等）：避免空图表伪装成无数据 -->
    <el-alert
      v-if="unavailable"
      title="统计暂不可用（ClickHouse）"
      description="延迟趋势与 Context 历史数据当前无法获取，请稍后重试"
      type="warning"
      show-icon
      :closable="false"
    />
    <template v-else>
      <div class="bg-t-surface border rounded-lg p-4 mb-4">
        <h4 class="text-base font-medium mb-2">延迟趋势</h4>
        <div ref="latencyRef" class="h-64" />
      </div>
      <div class="bg-t-surface border rounded-lg p-4 mb-4">
        <h4 class="text-base font-medium mb-2">请求走势</h4>
        <div ref="requestsRef" class="h-48" />
      </div>
      <div class="bg-t-surface border rounded-lg p-4">
        <h4 class="text-base font-medium mb-2">Context 维度</h4>
        <VirtualTable :data="contextData" border v-loading="loading" max-height="min(400px, 50dvh)">
          <VirtualTableColumn prop="context_key" label="Context" width="160">
            <template #default="{ row }"><span class="cursor-pointer" @click="copy(row.context_key)" title="点击复制">{{ row.context_key }}</span></template>
          </VirtualTableColumn>
          <VirtualTableColumn semantic="count" label="请求数" width="100">
            <template #default="{ row }">{{ tools.formatNumber(Number(row.requests)) }}</template>
          </VirtualTableColumn>
          <VirtualTableColumn semantic="rate" label="成功率" width="100">
            <template #default="{ row }">{{ (Number(row.success_rate) * 100).toFixed(1) }}%</template>
          </VirtualTableColumn>
          <VirtualTableColumn semantic="duration" label="平均延迟" width="100">
            <template #default="{ row }">{{ tools.formatLatency(Math.round(Number(row.avg_latency))) }}</template>
          </VirtualTableColumn>
          <VirtualTableColumn label="错误数" width="100">
            <template #default="{ row }">{{ Number(row.errors) }}</template>
          </VirtualTableColumn>
        </VirtualTable>
      </div>
    </template>
  </el-dialog>
</template>

<script setup>
import { nextTick, onBeforeUnmount, ref, watch } from 'vue'
import { Refresh } from '@element-plus/icons-vue'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { echarts, chartDarkMode, getChartColors } from '@/shared/libs/echarts.js'
import { formatDateTimeShort } from '@/shared/libs/lib.js'
import * as httpApis from '../http_api.js'
import * as tools from '../tools.js'
import { copy } from '../tools.js'

const visible = ref(false)
const proxyName = ref('')
const proxyId = ref(0)
const timeRange = ref('1h')
const loading = ref(false)
const unavailable = ref(false)
const contextData = ref([])
const latencyRef = ref(null)
const requestsRef = ref(null)
let latencyChart = null
let requestsChart = null

const formatMinuteLabel = (minute, range) => {
  const local = formatDateTimeShort(minute)
  if (range === '7d') return local.slice(5, 13)
  if (range === '24h') return local.slice(5, 16)
  return local.slice(11, 16)
}

const disposeCharts = () => {
  latencyChart?.dispose(); latencyChart = null
  requestsChart?.dispose(); requestsChart = null
}

const renderProxyLatency = (data) => {
  if (!latencyRef.value) return
  const { textColor, gridColor, tooltipBg, tooltipText } = getChartColors()
  if (!latencyChart) latencyChart = echarts.init(latencyRef.value)
  if (!data.length) { latencyChart.setOption({ title: { text: '暂无数据', left: 'center', top: 'center', textStyle: { color: textColor, fontSize: 14 } }, xAxis: { show: false }, yAxis: { show: false }, series: [] }, true); return }
  const times = data.map(d => formatMinuteLabel(d.minute, timeRange.value))
  latencyChart.setOption({
    tooltip: { trigger: 'axis', backgroundColor: tooltipBg, textStyle: { color: tooltipText, fontSize: 14 } },
    legend: { data: ['平均', 'P95', 'P99'], textStyle: { color: textColor, fontSize: 14 }, top: 0 },
    grid: { left: 50, right: 20, top: 35, bottom: 25 },
    xAxis: { type: 'category', data: times, axisLabel: { color: textColor, fontSize: 14 }, axisLine: { lineStyle: { color: gridColor } } },
    yAxis: { type: 'value', name: 'ms', axisLabel: { color: textColor, fontSize: 14 }, splitLine: { lineStyle: { color: gridColor } } },
    series: [
      { name: '平均', type: 'line', data: data.map(d => Math.round(Number(d.avg_latency))), smooth: true, lineStyle: { width: 2 }, areaStyle: { opacity: 0.1 } },
      { name: 'P95', type: 'line', data: data.map(d => Math.round(Number(d.p95))), smooth: true, lineStyle: { width: 1, type: 'dashed' } },
      { name: 'P99', type: 'line', data: data.map(d => Math.round(Number(d.p99))), smooth: true, lineStyle: { width: 1, type: 'dotted' } },
    ],
  }, true)
}

const renderProxyRequests = (data) => {
  if (!requestsRef.value) return
  const { textColor, gridColor, tooltipBg, tooltipText } = getChartColors()
  if (!requestsChart) requestsChart = echarts.init(requestsRef.value)
  if (!data.length) { requestsChart.setOption({ title: { text: '暂无数据', left: 'center', top: 'center', textStyle: { color: textColor, fontSize: 14 } }, xAxis: { show: false }, yAxis: { show: false }, series: [] }, true); return }
  const times = data.map(d => formatMinuteLabel(d.minute, timeRange.value))
  requestsChart.setOption({
    tooltip: { trigger: 'axis', backgroundColor: tooltipBg, textStyle: { color: tooltipText, fontSize: 14 } },
    legend: { data: ['请求数', '错误数'], textStyle: { color: textColor, fontSize: 14 }, top: 0 },
    grid: { left: 50, right: 20, top: 35, bottom: 25 },
    xAxis: { type: 'category', data: times, axisLabel: { color: textColor, fontSize: 14 }, axisLine: { lineStyle: { color: gridColor } } },
    yAxis: { type: 'value', axisLabel: { color: textColor, fontSize: 14 }, splitLine: { lineStyle: { color: gridColor } } },
    series: [
      { name: '请求数', type: 'bar', data: data.map(d => Number(d.requests)), itemStyle: { color: '#409eff' } },
      { name: '错误数', type: 'bar', data: data.map(d => Number(d.errors)), itemStyle: { color: '#f56c6c' } },
    ],
  }, true)
}

const loadProxyStats = async () => {
  loading.value = true
  const [trendRes, ctxRes] = await Promise.all([
    httpApis.getProxyLatencyTrendApi(proxyId.value, { timeRange: timeRange.value }),
    httpApis.getProxyContextHistoryApi(proxyId.value, { timeRange: timeRange.value }),
  ])
  loading.value = false
  if (trendRes.code !== 200 || ctxRes.code !== 200) {
    unavailable.value = true
    contextData.value = []
    disposeCharts()
    return
  }
  unavailable.value = false
  contextData.value = ctxRes.data ?? []
  await nextTick()
  renderProxyLatency(trendRes.data ?? [])
  renderProxyRequests(trendRes.data ?? [])
}

const open = async (row) => {
  proxyName.value = row.name
  proxyId.value = row.id
  timeRange.value = '1h'
  unavailable.value = false
  visible.value = true
  await nextTick()
  loadProxyStats()
}

watch(visible, (val) => {
  if (!val) disposeCharts()
})

watch(chartDarkMode, () => {
  if (!visible.value) return
  disposeCharts()
  nextTick(loadProxyStats)
})

onBeforeUnmount(disposeCharts)

defineExpose({ open })
</script>

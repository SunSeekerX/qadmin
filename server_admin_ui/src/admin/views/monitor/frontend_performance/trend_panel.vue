<template>
  <div>
    <div class="flex flex-wrap gap-2 items-center mb-2 text-sm"><span>{{ metricLabel(metric) }}小时趋势</span><el-select v-model="trendGroup" filterable placeholder="趋势入口与页大小" class="!field-w-60"><el-option v-for="group in trendGroups" :key="group.key" :value="group.key" :label="group.label" /></el-select><span class="text-t-secondary">按入口与页大小分开;缺失时段留空</span><el-radio-group v-if="metric === 'http'" v-model="chartMeasure"><el-radio-button value="duration">耗时</el-radio-button><el-radio-button value="errorRate">失败率</el-radio-button></el-radio-group></div>
    <div ref="chartElement" class="h-64 w-full" role="img" :aria-label="metricLabel(metric) + '百分位趋势'" />
    <el-empty v-if="!trend.length" description="此筛选范围没有小时聚合数据" :image-size="48" class="!-mt-55 !h-55 pointer-events-none" />
    <div class="flex flex-wrap items-center gap-2 my-3">
      <span>版本对比</span>
      <el-select v-model="comparisonApp" class="!field-w-32" placeholder="比较入口"><el-option v-for="app in releaseApps" :key="app" :value="app" :label="appLabel(app)" /></el-select>
      <el-select v-model="comparisonPageSize" class="!field-w-36" placeholder="比较页大小"><el-option v-for="size in releasePageSizes" :key="size" :value="size" :label="pageSizeLabel(size)" /></el-select>
      <el-select v-model="baseline" clearable filterable placeholder="基准版本" class="!field-w-52"><el-option v-for="row in comparisonReleases" :key="row.release" :value="row.release" :label="row.release || '未提供版本'" /></el-select>
      <el-select v-model="current" clearable filterable placeholder="比较版本" class="!field-w-52"><el-option v-for="row in comparisonReleases" :key="row.release" :value="row.release" :label="row.release || '未提供版本'" /></el-select>
      <span v-if="comparison" class="text-sm" :class="comparison.delta > 0 ? 'text-[var(--el-color-danger)]' : 'text-[var(--el-color-success)]'">P75 {{ comparison.delta > 0 ? '增加' : '降低' }} {{ Math.abs(comparison.delta).toFixed(1) }}%</span>
      <span class="text-sm text-t-secondary">仅比较同入口、同页大小;沿用页面、设备和浏览器筛选</span>
    </div>
    <VirtualTable ref="table" :data="releases" :height="tableHeight" :default-sort="{ prop: 'count', order: 'descending' }" empty-text="没有可比较的版本数据" class="monitor-table" :fit="false">
      <VirtualTableColumn label="版本" width="280"><template #default="{ row }"><CopyText :value="row.release" placeholder="未提供版本" nowrap /></template></VirtualTableColumn>
      <VirtualTableColumn label="入口" width="110"><template #default="{ row }">{{ appLabel(row.app) }}</template></VirtualTableColumn>
      <VirtualTableColumn prop="pageSize" label="记录页大小" width="125" sortable><template #default="{ row }"><CopyText :value="pageSizeLabel(row.pageSize)" :copy-value="row.pageSize" /></template></VirtualTableColumn>
      <VirtualTableColumn prop="count" label="基础样本" width="120" sortable><template #default="{ row }"><TableMetric :value="row.count" /></template></VirtualTableColumn>
      <VirtualTableColumn prop="p75" :label="'P75' + unitLabel" width="140" sortable><template #default="{ row }"><CopyText :value="metricText(row.p75, metric)" :copy-value="row.p75" /></template></VirtualTableColumn>
      <VirtualTableColumn prop="p95" :label="'P95' + unitLabel" width="140" sortable><template #default="{ row }"><CopyText :value="metricText(row.p95, metric)" :copy-value="row.p95" /></template></VirtualTableColumn>
      <VirtualTableColumn v-if="metric === 'http'" prop="errorCount" label="失败请求" width="115" sortable><template #default="{ row }"><TableMetric :value="row.errorCount" /></template></VirtualTableColumn>
      <VirtualTableColumn v-if="metric === 'http'" prop="errorRate" label="失败率" width="115" sortable><template #default="{ row }"><CopyText :value="errorRateText(row.errorRate)" :copy-value="row.errorRate" /></template></VirtualTableColumn>
    </VirtualTable>
  </div>
</template>

<script setup>
import { computed, nextTick, onActivated, onBeforeUnmount, onDeactivated, onMounted, ref, watch } from 'vue'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { echarts, chartDarkMode } from '@/shared/libs/echarts.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import CopyText from '@/admin/components/CopyText/index.vue'
import TableMetric from '@/admin/components/table_metric/index.vue'
import { appLabel, compareValue, errorRateText, metricLabel, metricText, metricUnit, pageSizeLabel } from './model.js'

const props = defineProps({ trend: { type: Array, required: true }, releases: { type: Array, required: true }, metric: { type: String, required: true } })
const baseline = ref('')
const current = ref('')
const comparisonApp = ref('admin')
const comparisonPageSize = ref(0)
const chartMeasure = ref('duration')
const trendGroup = ref('')
const trendGroups = computed(() => [...new Map(props.trend.map((row) => {
  const key = JSON.stringify([row.app, row.pageSize])
  return [key, { key, label: `${appLabel(row.app)} / ${pageSizeLabel(row.pageSize)}` }]
})).values()])
const releaseApps = computed(() => [...new Set(props.releases.map((row) => row.app))])
const releasePageSizes = computed(() => [...new Set(props.releases.filter((row) => row.app === comparisonApp.value).map((row) => row.pageSize))].sort((a, b) => a - b))
const comparisonReleases = computed(() => props.releases.filter((row) => row.app === comparisonApp.value && row.pageSize === comparisonPageSize.value))
const chartElement = ref(null)
const table = ref(null)
const tableHeight = useTableMaxHeight(table, 40, true)
const unitLabel = computed(() => metricUnit(props.metric) ? ` (${metricUnit(props.metric)})` : '')
const comparison = computed(() => {
  const base = comparisonReleases.value.find((row) => row.release === baseline.value)
  const now = comparisonReleases.value.find((row) => row.release === current.value)
  const delta = compareValue(now?.p75, base?.p75)
  return baseline.value && current.value && delta != null ? { delta } : null
})
let chart
let observer
const render = () => {
  if (!chartElement.value) return
  if (!chart) chart = echarts.init(chartElement.value, chartDarkMode.value ? 'dark' : undefined)
  const rows = props.trend.filter((row) => row.metric === props.metric && JSON.stringify([row.app, row.pageSize]) === trendGroup.value).slice().sort((a, b) => new Date(a.hour).getTime() - new Date(b.hour).getTime())
  const groups = [...new Map(rows.map((row) => [JSON.stringify([row.app, row.pageSize]), { app: row.app, pageSize: row.pageSize }])).values()]
  const isRate = props.metric === 'http' && chartMeasure.value === 'errorRate'
  const series = groups.flatMap(({ app, pageSize }) => (isRate ? ['errorRate'] : ['p75', 'p95']).map((key) => {
    const values = rows.filter((row) => row.app === app && row.pageSize === pageSize)
    return { name: `${appLabel(app)} / ${pageSizeLabel(pageSize)} / ${isRate ? '失败率' : key.toUpperCase()}`, type: 'line', showSymbol: values.length < 30, connectNulls: false, data: points(values, key) }
  }))
  chart.setOption({
    backgroundColor: 'transparent', animation: false,
    tooltip: { trigger: 'axis', renderMode: 'richText', valueFormatter: (value) => isRate ? errorRateText(value) : metricText(value, props.metric) },
    legend: { top: 0, bottom: 'auto', data: series.map((item) => item.name) }, grid: { left: 68, right: 20, top: 45, bottom: 40 },
    xAxis: { type: 'time', axisLabel: { hideOverlap: true, formatter: (value) => formatDateTime(value).slice(5, 16) } },
    yAxis: { type: 'value', name: isRate ? '失败率' : metricUnit(props.metric), min: 0, ...(isRate ? { max: 1, axisLabel: { formatter: (value) => errorRateText(value) } } : {}) },
    series,
  }, true)
}
// 不把跨小时缺样本的断点连成连续趋势.
const points = (rows, key) => rows.flatMap((row, index) => {
  const time = new Date(row.hour).getTime()
  const previous = index ? new Date(rows[index - 1].hour).getTime() : time
  return [...(time - previous > 3600000 ? [[previous + 3600000, null]] : []), [time, row[key] ?? null]]
})
watch(() => [props.trend, props.metric, chartMeasure.value, trendGroup.value], async () => { await nextTick(); render() })
watch(trendGroups, (groups) => { if (!groups.some((group) => group.key === trendGroup.value)) trendGroup.value = groups[0]?.key ?? '' }, { immediate: true })
watch(chartDarkMode, () => { chart?.dispose(); chart = null; render() })
watch(releaseApps, (apps) => { if (!apps.includes(comparisonApp.value)) comparisonApp.value = apps[0] ?? 'admin' }, { immediate: true })
watch(releasePageSizes, (sizes) => { if (!sizes.includes(comparisonPageSize.value)) comparisonPageSize.value = sizes[0] ?? 0 }, { immediate: true })
watch(comparisonReleases, (rows) => {
  if (!rows.some((row) => row.release === baseline.value)) baseline.value = ''
  if (!rows.some((row) => row.release === current.value)) current.value = ''
})
onMounted(() => { render(); observer = new ResizeObserver(() => chart?.resize()); observer.observe(chartElement.value) })
onActivated(render)
onDeactivated(() => { chart?.dispose(); chart = null })
onBeforeUnmount(() => { observer?.disconnect(); chart?.dispose(); chart = null })
</script>

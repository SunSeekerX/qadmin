<template>
  <div class="flex flex-col gap-3 min-h-0">
    <section class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] p-3">
      <div class="flex flex-wrap items-center justify-between gap-2 mb-2">
        <div class="flex flex-wrap items-center gap-2">
          <span class="font-semibold text-[var(--el-text-color-primary)]">{{ perfModel.metricLabel(metric) }} 小时趋势</span>
          <el-select v-model="trendGroup" filterable placeholder="趋势入口与页大小" class="!field-w-56">
            <el-option v-for="group in trendGroups" :key="group.key" :value="group.key" :label="group.label" />
          </el-select>
        </div>
        <el-radio-group v-if="metric === 'http'" v-model="chartMeasure">
          <el-radio-button value="duration">耗时</el-radio-button>
          <el-radio-button value="errorRate">失败率</el-radio-button>
        </el-radio-group>
      </div>
      <div ref="chartElement" class="h-64 w-full" role="img" :aria-label="perfModel.metricLabel(metric) + '百分位趋势'" />
      <div v-if="!trend.length" class="-mt-55 h-55 flex items-center justify-center text-sm text-[var(--el-text-color-secondary)] pointer-events-none select-none">此筛选范围没有小时聚合数据</div>
    </section>

    <AdminFilterBar>
      <template #quick>
        <span class="font-semibold text-[var(--el-text-color-primary)]">版本对比</span>
      </template>
      <template #headerRight>
        <AdminStatusDot
          v-if="comparison"
          :type="comparison.delta > 0 ? 'danger' : 'success'"
          :label="`P75 ${comparison.delta > 0 ? '增加' : '降低'} ${Math.abs(comparison.delta).toFixed(1)}%`"
        />
      </template>

      <el-select v-model="comparisonApp" filterable data-filter-ignore class="!field-w-32" placeholder="比较入口">
        <el-option v-for="app in releaseApps" :key="app" :value="app" :label="perfModel.appLabel(app)" />
      </el-select>
      <el-select v-model="comparisonPageSize" filterable data-filter-ignore class="!field-w-36" placeholder="比较页大小">
        <el-option v-for="size in releasePageSizes" :key="size" :value="size" :label="perfModel.pageSizeLabel(size)" />
      </el-select>
      <el-select v-model="baseline" clearable filterable placeholder="基准版本" class="!field-w-52">
        <el-option v-for="row in comparisonReleases" :key="row.release" :value="row.release" :label="row.release || '未提供版本'" />
      </el-select>
      <el-select v-model="current" clearable filterable placeholder="比较版本" class="!field-w-52">
        <el-option v-for="row in comparisonReleases" :key="row.release" :value="row.release" :label="row.release || '未提供版本'" />
      </el-select>
    </AdminFilterBar>

    <VirtualTable
      ref="table"
      :data="releases"
      :height="tableHeight"
      :default-sort="{ prop: 'count', order: 'descending' }"
      empty-text="没有可比较的版本数据"
      class="monitor-table"
    >
      <VirtualTableColumn label="版本" min-width="200">
        <template #default="{ row }"><CopyText :value="row.release" placeholder="未提供版本" class="font-mono" nowrap /></template>
      </VirtualTableColumn>
      <VirtualTableColumn label="入口" width="105">
        <template #default="{ row }">{{ perfModel.appLabel(row.app) }}</template>
      </VirtualTableColumn>
      <VirtualTableColumn prop="pageSize" label="记录页大小" width="125" sortable>
        <template #default="{ row }"><CopyText :value="perfModel.pageSizeLabel(row.pageSize)" :copy-value="row.pageSize" /></template>
      </VirtualTableColumn>
      <VirtualTableColumn semantic="count" prop="count" label="基础样本" width="115" sortable>
        <template #default="{ row }"><TableMetric :value="row.count" /></template>
      </VirtualTableColumn>
      <VirtualTableColumn prop="p75" :label="'P75' + unitLabel" width="125" sortable>
        <template #default="{ row }"><CopyText :value="perfModel.metricText(row.p75, metric)" :copy-value="row.p75" class="font-mono tabular-nums" nowrap /></template>
      </VirtualTableColumn>
      <VirtualTableColumn prop="p95" :label="'P95' + unitLabel" width="125" sortable>
        <template #default="{ row }"><CopyText :value="perfModel.metricText(row.p95, metric)" :copy-value="row.p95" class="font-mono tabular-nums" nowrap /></template>
      </VirtualTableColumn>
      <VirtualTableColumn v-if="metric === 'http'" prop="errorCount" label="失败请求" width="110" sortable>
        <template #default="{ row }"><TableMetric :value="row.errorCount" /></template>
      </VirtualTableColumn>
      <VirtualTableColumn v-if="metric === 'http'" prop="errorRate" label="失败率" width="105" sortable>
        <template #default="{ row }"><CopyText :value="perfModel.errorRateText(row.errorRate)" :copy-value="row.errorRate" class="font-mono tabular-nums" nowrap /></template>
      </VirtualTableColumn>
    </VirtualTable>
  </div>
</template>

<script setup>
import { computed, nextTick, onActivated, onBeforeUnmount, onDeactivated, onMounted, ref, watch } from 'vue'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TableMetric from '@/admin/components/table_metric/index.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { chartDarkMode, echarts } from '@/shared/libs/echarts.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import * as perfModel from './model.js'

const props = defineProps({
  trend: { type: Array, required: true },
  releases: { type: Array, required: true },
  metric: { type: String, required: true },
})

const baseline = ref('')
const current = ref('')
const comparisonApp = ref('admin')
const comparisonPageSize = ref(0)
const chartMeasure = ref('duration')
const trendGroup = ref('')

const trendGroups = computed(() => [...new Map(props.trend.map((row) => {
  const key = JSON.stringify([row.app, row.pageSize])
  return [key, { key, label: `${perfModel.appLabel(row.app)} / ${perfModel.pageSizeLabel(row.pageSize)}` }]
})).values()])
const releaseApps = computed(() => [...new Set(props.releases.map((row) => row.app))])
const releasePageSizes = computed(() => [...new Set(props.releases.filter((row) => row.app === comparisonApp.value).map((row) => row.pageSize))].sort((a, b) => a - b))
const comparisonReleases = computed(() => props.releases.filter((row) => row.app === comparisonApp.value && row.pageSize === comparisonPageSize.value))

const chartElement = ref(null)
const table = ref(null)
const tableHeight = useTableMaxHeight(table, 40)
const unitLabel = computed(() => perfModel.metricUnit(props.metric) ? ` (${perfModel.metricUnit(props.metric)})` : '')
const comparison = computed(() => {
  const base = comparisonReleases.value.find((row) => row.release === baseline.value)
  const now = comparisonReleases.value.find((row) => row.release === current.value)
  const delta = perfModel.compareValue(now?.p75, base?.p75)
  return baseline.value && current.value && delta != null ? { delta } : null
})

let chart
let observer

const render = () => {
  if (!chartElement.value) return
  if (!chart) chart = echarts.init(chartElement.value, chartDarkMode.value ? 'dark' : undefined)
  const rows = props.trend
    .filter((row) => row.metric === props.metric && JSON.stringify([row.app, row.pageSize]) === trendGroup.value)
    .slice()
    .sort((a, b) => new Date(a.hour).getTime() - new Date(b.hour).getTime())
  const groups = [...new Map(rows.map((row) => [JSON.stringify([row.app, row.pageSize]), { app: row.app, pageSize: row.pageSize }])).values()]
  const isRate = props.metric === 'http' && chartMeasure.value === 'errorRate'
  const series = groups.flatMap(({ app, pageSize }) => (isRate ? ['errorRate'] : ['p75', 'p95']).map((key) => {
    const values = rows.filter((row) => row.app === app && row.pageSize === pageSize)
    return {
      name: `${perfModel.appLabel(app)} / ${perfModel.pageSizeLabel(pageSize)} / ${isRate ? '失败率' : key.toUpperCase()}`,
      type: 'line',
      showSymbol: values.length < 30,
      connectNulls: false,
      data: points(values, key),
    }
  }))
  chart.setOption({
    backgroundColor: 'transparent',
    animation: false,
    tooltip: { trigger: 'axis', renderMode: 'richText', valueFormatter: (value) => isRate ? perfModel.errorRateText(value) : perfModel.metricText(value, props.metric) },
    legend: { top: 0, bottom: 'auto', data: series.map((item) => item.name) },
    grid: { left: 68, right: 20, top: 45, bottom: 40 },
    xAxis: { type: 'time', axisLabel: { hideOverlap: true, formatter: (value) => formatDateTime(value).slice(5, 16) } },
    yAxis: { type: 'value', name: isRate ? '失败率' : perfModel.metricUnit(props.metric), min: 0, ...(isRate ? { max: 1, axisLabel: { formatter: (value) => perfModel.errorRateText(value) } } : {}) },
    series,
  }, true)
}

// 不把跨小时缺样本的断点连成连续趋势。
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

<template>
  <div class="app-container flex flex-col gap-3 min-h-0" v-loading="pageLoading">
    <AdminFilterBar :show-form="false">
      <template #quick>
        <span class="font-semibold text-[var(--el-text-color-primary)]">缓存监控</span>
        <AdminStatusDot
          v-if="cache.info"
          type="success"
          :label="`Redis ${cache.info.redis_version || '-'} · ${cache.info.redis_mode === 'standalone' ? '单机' : '集群'}`"
        />
      </template>
      <template #headerRight>
        <el-button icon="Refresh" :loading="pageLoading" @click="getList">刷新</el-button>
      </template>
    </AdminFilterBar>

    <section class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] overflow-hidden">
      <header class="flex flex-wrap items-center justify-between gap-2 px-3.5 py-2 border-0 border-b border-solid border-[var(--el-border-color-extra-light)] bg-[var(--el-fill-color-lighter)]">
        <div class="flex items-center gap-1.5 font-semibold text-[var(--el-text-color-primary)]">
          <Monitor class="w-4 h-4 shrink-0" aria-hidden="true" />
          <span>基本信息</span>
        </div>
      </header>
      <div class="grid grid-cols-2 sm:grid-cols-3 lg:grid-cols-4 gap-3 p-3.5">
        <div
          v-for="item in infoItems"
          :key="item.label"
          class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] px-3 py-2 min-w-0"
        >
          <div class="text-[var(--el-text-color-secondary)] mb-1">{{ item.label }}</div>
          <div class="font-semibold text-[var(--el-text-color-primary)] min-w-0">
            <CopyText :value="item.value" :class="item.mono ? 'font-mono tabular-nums' : ''" nowrap />
          </div>
        </div>
      </div>
    </section>

    <div class="grid grid-cols-1 lg:grid-cols-2 gap-3">
      <section class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] overflow-hidden">
        <header class="flex items-center gap-1.5 px-3.5 py-2 border-0 border-b border-solid border-[var(--el-border-color-extra-light)] bg-[var(--el-fill-color-lighter)] font-semibold text-[var(--el-text-color-primary)]">
          <PieChart class="w-4 h-4 shrink-0" aria-hidden="true" />
          <span>命令统计</span>
        </header>
        <div class="p-3">
          <div ref="commandstats" class="h-[380px] w-full" />
        </div>
      </section>

      <section class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] overflow-hidden">
        <header class="flex items-center gap-1.5 px-3.5 py-2 border-0 border-b border-solid border-[var(--el-border-color-extra-light)] bg-[var(--el-fill-color-lighter)] font-semibold text-[var(--el-text-color-primary)]">
          <Odometer class="w-4 h-4 shrink-0" aria-hidden="true" />
          <span>内存信息</span>
        </header>
        <div class="p-3">
          <div ref="usedmemory" class="h-[380px] w-full" />
        </div>
      </section>
    </div>
  </div>
</template>

<script setup name="Cache">
import { computed, nextTick, onBeforeUnmount, onMounted, ref } from 'vue'
import * as echarts from 'echarts'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import { getCache } from '@/admin/libs/http_api.js'

const cache = ref({})
const commandstats = ref(null)
const usedmemory = ref(null)
const pageLoading = ref(false)

let commandStatsChart = null
let usedMemoryChart = null

const infoItems = computed(() => {
  const info = cache.value?.info
  if (!info) return []
  const cpuRaw = Number.parseFloat(info.used_cpu_user_children)
  return [
    { label: 'Redis 版本', value: info.redis_version, mono: true },
    { label: '运行模式', value: info.redis_mode === 'standalone' ? '单机' : '集群' },
    { label: '端口', value: info.tcp_port, mono: true },
    { label: '客户端数', value: info.connected_clients, mono: true },
    { label: '运行时间 (天)', value: info.uptime_in_days, mono: true },
    { label: '使用内存', value: info.used_memory_human, mono: true },
    { label: '使用 CPU', value: Number.isFinite(cpuRaw) ? cpuRaw.toFixed(2) : '-', mono: true },
    { label: '内存配置', value: info.maxmemory_human || '0B', mono: true },
    { label: 'AOF 是否开启', value: String(info.aof_enabled) === '0' ? '否' : '是' },
    { label: 'RDB 是否成功', value: info.rdb_last_bgsave_status },
    { label: 'Key 数量', value: cache.value?.dbSize ?? '-', mono: true },
    { label: '网络入口 / 出口', value: `${info.instantaneous_input_kbps ?? 0}kps / ${info.instantaneous_output_kbps ?? 0}kps`, mono: true },
  ]
})

const renderCharts = () => {
  const info = cache.value?.info
  if (!info) return

  if (commandstats.value) {
    commandStatsChart?.dispose()
    commandStatsChart = echarts.init(commandstats.value, 'macarons')
    commandStatsChart.setOption({
      tooltip: {
        trigger: 'item',
        formatter: '{a} <br/>{b} : {c} ({d}%)',
      },
      series: [
        {
          name: '命令',
          type: 'pie',
          roseType: 'radius',
          radius: [15, 95],
          center: ['50%', '45%'],
          label: { fontSize: 14 },
          data: cache.value.commandStats || [],
          animationEasing: 'cubicInOut',
          animationDuration: 1000,
        },
      ],
    })
  }

  if (usedmemory.value) {
    usedMemoryChart?.dispose()
    usedMemoryChart = echarts.init(usedmemory.value, 'macarons')
    usedMemoryChart.setOption({
      tooltip: {
        formatter: `{b} <br/>{a} : ${info.used_memory_human || '-'}`,
      },
      series: [
        {
          name: '峰值',
          type: 'gauge',
          min: 0,
          max: 1000,
          axisLabel: { fontSize: 14 },
          title: { fontSize: 14 },
          detail: {
            fontSize: 20,
            formatter: info.used_memory_human || '-',
          },
          data: [
            {
              value: Number.parseFloat(info.used_memory_human) || 0,
              name: '内存消耗',
            },
          ],
        },
      ],
    })
  }
}

const getList = async () => {
  pageLoading.value = true
  const response = await getCache()
  pageLoading.value = false
  if (!response?.data) return
  cache.value = response.data
  await nextTick()
  renderCharts()
}

const handleResize = () => {
  commandStatsChart?.resize()
  usedMemoryChart?.resize()
}

onMounted(() => {
  window.addEventListener('resize', handleResize)
  void getList()
})

onBeforeUnmount(() => {
  window.removeEventListener('resize', handleResize)
  commandStatsChart?.dispose()
  usedMemoryChart?.dispose()
})
</script>

<template>
  <div class="app-container space-y-2">
    <!-- 首页仪表盘=运维监控数据，需 monitor:dashboard:query；无权限只显示欢迎态，不拉取不暴露 -->
    <template v-if="hasDashboardPerm">
      <!-- Worker 切换 -->
      <div class="flex flex-wrap items-center gap-2">
        <el-radio-group v-model="activeWorkerTab" class="flex-wrap">
          <el-radio-button value="cluster">集群 ({{ onlineWorkers.length }})</el-radio-button>
          <el-radio-button v-for="w in onlineWorkers" :key="w.id" :value="w.id">
            {{ workerTabLabel(w) }}
          </el-radio-button>
        </el-radio-group>
        <span class="ml-auto text-sm text-t-muted">每 5 秒自动刷新</span>
      </div>

      <!-- 主机: 资源指标 + 磁盘 -->
      <section :class="panelClass">
        <header :class="panelHeaderClass">
          <span class="flex items-center gap-1.5 font-medium">
            <span class="i-lucide-server" />
            主机
          </span>
          <span class="rounded px-1.5 text-sm" :class="scopeBadgeClass">
            {{ server.mem?.scope === 'container' ? '容器' : '整机' }}
          </span>
          <span class="text-sm text-t-muted">
            名称
            <span class="ml-1 break-all text-t">{{ server.sys?.computerName ?? '-' }}</span>
          </span>
          <span class="text-sm text-t-muted">
            IP
            <span class="ml-1 font-mono text-t">{{ server.sys?.computerIp ?? '-' }}</span>
          </span>
          <span class="text-sm text-t-muted">
            系统
            <span class="ml-1 text-t">{{ server.sys?.osName ?? '-' }} / {{ server.sys?.osArch ?? '-' }}</span>
          </span>
        </header>
        <div class="space-y-2 p-2">
          <div class="grid grid-cols-[repeat(auto-fit,minmax(min(180px,100%),1fr))] gap-2">
            <!-- CPU -->
            <div class="min-w-0 rounded-md bg-t-surface-alt px-3 py-2">
              <div class="flex flex-wrap items-center justify-between gap-x-2 text-sm text-t-muted">
                <span>CPU</span>
                <span class="min-w-0 break-words">{{ server.cpu?.brand }}</span>
              </div>
              <div class="flex items-baseline gap-0.5">
                <span class="font-mono text-xl font-semibold">{{ cpuMeter.total }}</span>
                <span class="text-sm text-t-muted">%</span>
              </div>
              <div class="mt-1 flex h-1.5 gap-px overflow-hidden rounded-full bg-[var(--t-border)]">
                <div class="h-full bg-t-primary" :style="{ width: clampPct(cpuMeter.user) + '%' }" />
                <div class="h-full bg-purple-400" :style="{ width: clampPct(cpuMeter.sys) + '%' }" />
              </div>
              <div class="mt-1 flex flex-wrap gap-x-2 text-sm text-t-muted">
                <span>
                  <span class="mr-1 inline-block h-2 w-2 rounded-sm bg-t-primary" />
                  用户
                  <span class="font-mono text-t">{{ server.cpu?.used ?? '-' }}%</span>
                </span>
                <span>
                  <span class="mr-1 inline-block h-2 w-2 rounded-sm bg-purple-400" />
                  系统
                  <span class="font-mono text-t">{{ server.cpu?.sys ?? '-' }}%</span>
                </span>
              </div>
              <div class="text-sm text-t-muted">
                <span class="font-mono text-t">{{ server.cpu?.physicalCores ?? '-' }}</span>
                核 /
                <span class="font-mono text-t">{{ server.cpu?.cpuNum ?? '-' }}</span>
                线程
              </div>
            </div>

            <!-- 内存 -->
            <div class="min-w-0 rounded-md bg-t-surface-alt px-3 py-2">
              <div class="text-sm text-t-muted">内存</div>
              <div class="flex items-baseline gap-0.5">
                <span class="font-mono text-xl font-semibold">{{ server.mem?.usage ?? '-' }}</span>
                <span class="text-sm text-t-muted">%</span>
              </div>
              <div class="mt-1 h-1.5 overflow-hidden rounded-full bg-[var(--t-border)]">
                <div class="h-full rounded-full" :class="meterClass(memPct)" :style="{ width: memPct + '%' }" />
              </div>
              <div class="mt-1 text-sm text-t-muted">
                已用
                <span class="font-mono text-t">{{ server.mem?.used ?? '-' }}</span>
                /
                <span class="font-mono text-t">{{ server.mem?.total ?? '-' }}</span>
                G
              </div>
              <div class="text-sm text-t-muted">
                可用
                <span class="font-mono text-t">{{ server.mem?.free ?? '-' }}</span>
                G
              </div>
            </div>

            <!-- 负载 -->
            <div class="min-w-0 rounded-md bg-t-surface-alt px-3 py-2">
              <div class="text-sm text-t-muted">Load 1 / 5 / 15</div>
              <div class="flex items-baseline gap-1.5 font-mono">
                <span class="text-xl font-semibold" :class="loadMeter.valueClass">{{ loadMeter.values[0] }}</span>
                <span class="text-sm text-t-secondary">{{ loadMeter.values[1] }}</span>
                <span class="text-sm text-t-secondary">{{ loadMeter.values[2] }}</span>
              </div>
              <div class="mt-1 text-sm text-t-muted">1 / 5 / 15 分钟平均负载</div>
            </div>

            <!-- NestJS Heap(Go 等非 Node worker 无 V8 堆, 协议不适用) -->
            <div v-if="showNodeCard" class="min-w-0 rounded-md bg-t-surface-alt px-3 py-2">
              <div class="flex flex-wrap items-center justify-between gap-x-2 text-sm text-t-muted">
                <span>Heap</span>
                <span class="min-w-0 break-words">{{ nodeScopeLabel }}</span>
              </div>
              <div class="flex items-baseline gap-0.5">
                <span class="font-mono text-xl font-semibold">{{ heapPct }}</span>
                <span class="text-sm text-t-muted">%</span>
              </div>
              <div class="mt-1 h-1.5 overflow-hidden rounded-full bg-[var(--t-border)]">
                <div class="h-full rounded-full" :class="meterClass(heapPct)" :style="{ width: heapPct + '%' }" />
              </div>
              <div class="mt-1 text-sm text-t-muted">
                <span class="font-mono text-t">{{ formatBytes(pm.memory?.heapUsed) }}</span>
                / {{ formatBytes(pm.memory?.heapSizeLimit) }}
                <span class="ml-1.5">RSS</span>
                <span class="ml-1 font-mono text-t">{{ formatBytes(pm.memory?.rss) }}</span>
              </div>
              <div class="flex flex-wrap gap-x-2 text-sm text-t-muted">
                <span>
                  External
                  <span class="font-mono text-t">{{ formatBytes(pm.memory?.external) }}</span>
                </span>
                <span>
                  ArrayBuffers
                  <span class="font-mono text-t">{{ formatBytes(pm.memory?.arrayBuffers) }}</span>
                </span>
              </div>
            </div>

            <!-- NestJS 事件循环延迟 -->
            <div v-if="showNodeCard" class="min-w-0 rounded-md bg-t-surface-alt px-3 py-2">
              <div class="flex flex-wrap items-center justify-between gap-x-2 text-sm text-t-muted">
                <span>EL P99</span>
                <span class="min-w-0 break-words">{{ nodeScopeLabel }}</span>
              </div>
              <div class="flex items-baseline gap-0.5">
                <span class="font-mono text-xl font-semibold" :class="elP99 > 50 ? 'text-red-500' : ''">
                  {{ elP99 }}
                </span>
                <span class="text-sm text-t-muted">ms</span>
              </div>
              <div class="mt-1 h-1.5 overflow-hidden rounded-full bg-[var(--t-border)]">
                <div class="h-full rounded-full" :class="meterClass(elPct)" :style="{ width: elPct + '%' }" />
              </div>
              <div class="mt-1 flex flex-wrap gap-x-2 text-sm text-t-muted">
                <span>
                  mean
                  <span class="font-mono text-t">{{ pm.eventLoop?.mean ?? 0 }}</span>
                </span>
                <span>
                  p50
                  <span class="font-mono text-t">{{ pm.eventLoop?.p50 ?? 0 }}</span>
                </span>
                <span>
                  max
                  <span class="font-mono" :class="pm.eventLoop?.max > 200 ? 'text-red-500' : 'text-t'">
                    {{ pm.eventLoop?.max ?? 0 }}
                  </span>
                </span>
                <span>ms</span>
              </div>
              <div class="text-sm text-t-muted">刻度上限 200ms</div>
            </div>
          </div>

          <!-- 磁盘: 每盘一块 -->
          <div class="grid grid-cols-[repeat(auto-fill,minmax(min(280px,100%),1fr))] gap-2">
            <div v-for="row in server.sysFiles ?? []" :key="row.dirName" class="rounded-md bg-t-surface-alt px-3 py-2">
              <div class="flex flex-wrap items-baseline gap-x-2 text-sm text-t-muted">
                <span class="i-lucide-hard-drive self-center" />
                <span class="min-w-0 break-all font-mono text-t">{{ row.dirName }}</span>
                <span>{{ row.sysTypeName }}</span>
                <span class="ml-auto min-w-0 break-all font-mono">{{ row.typeName }}</span>
              </div>
              <div class="mt-1 flex items-center gap-2">
                <div class="h-1.5 flex-1 overflow-hidden rounded-full bg-[var(--t-border)]">
                  <div
                    class="h-full rounded-full"
                    :class="Number(row.usage) > 80 ? 'bg-t-danger' : 'bg-t-primary'"
                    :style="{ width: clampPct(Number(row.usage)) + '%' }"
                  />
                </div>
                <span class="font-mono text-sm font-semibold" :class="Number(row.usage) > 80 ? 'text-red-500' : ''">
                  {{ row.usage }}%
                </span>
              </div>
              <div class="mt-1 flex flex-wrap gap-x-3 text-sm text-t-muted">
                <span>
                  已用
                  <span class="font-mono text-blue-500">{{ row.used }}</span>
                  GB
                </span>
                <span>
                  可用
                  <span class="font-mono text-green-500">{{ row.free }}</span>
                  GB
                </span>
                <span>
                  总
                  <span class="font-mono text-t">{{ row.total }}</span>
                  GB
                </span>
              </div>
            </div>
          </div>
        </div>
      </section>

      <div class="grid grid-cols-1 gap-2 lg:grid-cols-2 2xl:grid-cols-3">
        <!-- 运行状态 -->
        <section :class="panelClass" class="lg:col-span-2 2xl:col-span-1">
          <header :class="panelHeaderClass">
            <span class="flex items-center gap-1.5 font-medium">
              <span class="i-lucide-activity" />
              运行状态
            </span>
            <span v-if="activeWorkerTab === 'cluster'" class="text-sm text-t-muted">
              {{ onlineWorkers.length }} 个实例, 点击行查看单实例
            </span>
            <span v-else class="font-mono text-sm text-t-muted">{{ currentWorkerLabel }}</span>
          </header>

          <!-- 集群: 每实例一行 -->
          <div v-if="activeWorkerTab === 'cluster'" class="p-2">
            <VirtualNativeTable :data="onlineWorkers" row-key="id" :widths="[160, 130, 90, 110, 110, 100, 100]" :max-height="240" label="运行实例" class="whitespace-nowrap text-sm">
              <template #header><tr class="text-left text-t-muted">
                  <th class="px-1 py-1 font-normal">实例</th>
                  <th class="px-1 py-1 text-right font-normal">运行时长</th>
                  <th class="px-1 py-1 text-right font-normal">CPU</th>
                  <th class="px-1 py-1 text-right font-normal">RSS</th>
                  <th class="px-1 py-1 text-right font-normal">Heap</th>
                  <th class="px-1 py-1 text-right font-normal">EL P99</th>
                  <th class="px-1 py-1 text-right font-normal">GC Max</th>
                </tr></template>
              <template #default="{ row: w }"><tr
                  :key="w.id"
                  tabindex="0"
                  class="cursor-pointer hover:bg-t-hover"
                  @click="selectWorker(w.id)"
                  @keydown.enter="selectWorker(w.id)"
                >
                  <td class="px-1 py-1">
                    <span class="mr-1.5 inline-block h-2 w-2 rounded-full bg-green-500" />
                    <span class="font-mono">{{ workerTabLabel(w) }}</span>
                  </td>
                  <td class="px-1 py-1 text-right text-t-secondary">
                    {{ getWorkerMetric(w, (m) => formatUptime(m.uptime)) }}
                  </td>
                  <td class="px-1 py-1 text-right font-mono">{{ getWorkerMetric(w, (m) => m.cpu.percent + '%') }}</td>
                  <td class="px-1 py-1 text-right font-mono">
                    {{ getWorkerMetric(w, (m) => formatBytes(m.memory?.rss)) }}
                  </td>
                  <td class="px-1 py-1 text-right font-mono">
                    {{ w.lang === 'nestjs' ? getWorkerMetric(w, (m) => formatBytes(m.memory?.heapUsed)) : '-' }}
                  </td>
                  <td
                    class="px-1 py-1 text-right font-mono"
                    :class="getWorkerMetricVal(w, (m) => m.eventLoop?.p99) > 50 ? 'text-red-500' : ''"
                  >
                    {{ w.lang === 'nestjs' ? getWorkerMetric(w, (m) => (m.eventLoop?.p99 ?? 0) + 'ms') : '-' }}
                  </td>
                  <td class="px-1 py-1 text-right font-mono">
                    {{ w.lang === 'nestjs' ? getWorkerMetric(w, (m) => (m.gc?.maxPauseMs ?? 0) + 'ms') : '-' }}
                  </td>
                </tr></template>
            </VirtualNativeTable>
          </div>

          <!-- 单实例: 详细指标 -->
          <div v-else :class="tileGridClass">
            <div v-for="item in filteredRuntimeItems" :key="item.label" :class="tileClass">
              <div :class="tileLabelClass">{{ item.label }}</div>
              <div :class="[tileValueClass, item.valueClass]">
                {{ item.value }}
                <span v-if="item.unit" class="text-sm font-normal text-t-muted">{{ item.unit }}</span>
              </div>
            </div>
          </div>
        </section>

        <!-- MySQL -->
        <section :class="panelClass">
          <header :class="panelHeaderClass">
            <span class="flex items-center gap-1.5 font-medium">
              <span class="i-lucide-database" />
              MySQL
            </span>
            <span class="text-sm text-t-muted">
              版本
              <span class="ml-1 font-mono text-t">{{ mysql.version ?? '-' }}</span>
            </span>
            <span class="text-sm text-t-muted">
              运行
              <span class="ml-1 text-green-500">{{ mysql.uptime ?? '-' }}</span>
            </span>
          </header>
          <div :class="tileGridClass">
            <div v-for="item in mysqlItems" :key="item.label" :class="tileClass">
              <div :class="tileLabelClass">{{ item.label }}</div>
              <div :class="[tileValueClass, item.valueClass]">
                {{ item.value }}
                <span v-if="item.unit" class="text-sm font-normal text-t-muted">{{ item.unit }}</span>
              </div>
            </div>
          </div>
          <div class="px-2 text-sm text-t-muted">连接池</div>
          <div v-if="!mysqlPoolNames.length" class="px-2 pb-2 text-sm text-t-muted">当前实例无连接池指标</div>
          <div v-else :class="tileGridClass">
            <div v-for="name in mysqlPoolNames" :key="name" :class="tileClass">
              <div :class="tileLabelClass">{{ name }}池</div>
              <div :class="[tileValueClass, poolTextClass(pm.mysqlPools[name])]">
                {{ pm.mysqlPools[name].total - pm.mysqlPools[name].free }}
                <span class="text-sm font-normal text-t-muted">/ {{ pm.mysqlPools[name].limit }}</span>
              </div>
              <div class="mt-1 h-1 overflow-hidden rounded-full bg-[var(--t-border)]">
                <div
                  class="h-full rounded-full"
                  :class="pm.mysqlPools[name].free === 0 ? 'bg-t-danger' : 'bg-t-primary'"
                  :style="{ width: poolPct(pm.mysqlPools[name]) + '%' }"
                />
              </div>
              <div class="mt-0.5 text-sm" :class="pm.mysqlPools[name].queued > 0 ? 'text-red-500' : 'text-t-muted'">
                等待 {{ pm.mysqlPools[name].queued }}
              </div>
            </div>
          </div>
        </section>

        <!-- Redis -->
        <section :class="panelClass">
          <header :class="panelHeaderClass">
            <span class="flex items-center gap-1.5 font-medium">
              <span class="i-lucide-layers" />
              Redis
            </span>
            <span class="text-sm text-t-muted">
              版本
              <span class="ml-1 font-mono text-t">{{ redis.info?.redis_version ?? '-' }}</span>
            </span>
            <span class="text-sm text-t-muted">
              模式
              <span class="ml-1 text-t">{{ redis.info?.redis_mode === 'standalone' ? '单机' : '集群' }}</span>
            </span>
            <span class="text-sm text-t-muted">
              运行
              <span class="ml-1 font-mono text-green-500">{{ redis.info?.uptime_in_days ?? '-' }}</span>
              天
            </span>
          </header>
          <div :class="tileGridClass">
            <div v-for="item in redisItems" :key="item.label" :class="tileClass">
              <div :class="tileLabelClass">{{ item.label }}</div>
              <div :class="[tileValueClass, item.valueClass]">
                {{ item.value }}
                <span v-if="item.unit" class="text-sm font-normal text-t-muted">{{ item.unit }}</span>
              </div>
            </div>
          </div>
        </section>

        <!-- ClickHouse -->
        <section :class="panelClass" class="lg:col-span-2 2xl:col-span-3">
          <header :class="panelHeaderClass">
            <span class="flex items-center gap-1.5 font-medium">
              <span class="i-lucide-chart-line" />
              ClickHouse
            </span>
            <span class="rounded px-1.5 text-sm" :class="clickhouseBadgeClass">
              {{ clickhouse.connected ? '正常' : '不可用' }}
            </span>
            <span class="text-sm text-t-muted">
              版本
              <span class="ml-1 font-mono text-t">{{ clickhouse.version || '-' }}</span>
            </span>
            <span class="text-sm text-t-muted">
              数据库
              <span class="ml-1 font-mono text-t">{{ clickhouse.database || '-' }}</span>
            </span>
            <span class="text-sm text-t-muted">
              运行
              <span class="ml-1 text-green-500">{{ clickhouse.uptime || '-' }}</span>
            </span>
          </header>
          <div :class="tileGridClass">
            <div v-for="item in clickhouseItems" :key="item.label" :class="tileClass">
              <div :class="tileLabelClass">{{ item.label }}</div>
              <div :class="[tileValueClass, item.valueClass]">{{ item.value }}</div>
            </div>
          </div>
          <div class="px-2 text-sm text-t-muted">占用最大的表 (条长 = 占总磁盘占用比例)</div>
          <div v-if="!clickhouse.topTables?.length" class="px-2 pb-2 text-sm text-t-muted">暂无数据</div>
          <div v-else class="grid grid-cols-[repeat(auto-fill,minmax(min(260px,100%),1fr))] gap-2 p-2">
            <div v-for="t in clickhouse.topTables" :key="t.tableName" :class="tileClass">
              <div class="break-all font-mono text-sm text-t-secondary">{{ t.tableName }}</div>
              <div class="flex items-baseline gap-2">
                <span class="font-mono text-base font-semibold text-purple-400">{{ formatBytes(t.bytes) }}</span>
                <span class="text-sm text-t-muted">
                  <span class="font-mono text-t">{{ formatNumber(t.rows) }}</span>
                  行
                </span>
              </div>
              <div class="mt-1 h-1 overflow-hidden rounded-full bg-[var(--t-border)]">
                <div class="h-full rounded-full bg-purple-400" :style="{ width: tableBytesPct(t.bytes) + '%' }" />
              </div>
            </div>
          </div>
        </section>
      </div>
    </template>
    <el-empty v-else :image-size="120" description="欢迎使用，当前账号无监控查看权限" />
  </div>
</template>

<script setup name="Dashboard">
import { ref, watch, onMounted, computed, onUnmounted, onActivated, onDeactivated } from 'vue'

import VirtualNativeTable from '@/shared/components/virtual_native_table.vue'
import { getDashboardApi } from '@/admin/libs/http_api.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'
import { createRealtimeUpdater } from '@/shared/libs/realtime_flash.js'
import { hasPermiOr } from '@/admin/libs/permission.js'

// 首页仪表盘暴露运维监控数据（server/mysql/redis/host/进程），需 monitor:dashboard:query；无权限则不拉取、显示欢迎态
const hasDashboardPerm = hasPermiOr(['monitor:dashboard:query'])
const server = ref({})
const mysql = ref({})
const redis = ref({})
const clickhouse = ref({})
const rawPm = ref({}) // 当前 worker 实时 processMetrics（fallback）

// ========== 面板与指标块样式 ==========

const panelClass = 'min-w-0 rounded-lg border border-solid border-[var(--t-border)] bg-t-surface'
const panelHeaderClass =
  'flex flex-wrap items-center gap-x-3 gap-y-1 border-0 border-b border-solid border-[var(--t-border)] px-3 py-1.5'
// 指标格不截断: 窄格或大字号档下标签/数值换行, 保证信息完整可见
const tileGridClass = 'grid grid-cols-[repeat(auto-fill,minmax(min(112px,100%),1fr))] gap-1.5 p-2'
const tileClass = 'min-w-0 rounded bg-t-surface-alt px-2 py-1.5'
const tileLabelClass = 'break-words text-sm leading-tight text-t-muted'
const tileValueClass = 'break-words font-mono text-base font-semibold leading-snug'

// ========== Worker 切换 ==========

const activeWorkerTab = ref(storage.get(SysKeys.dashboardWorkerTab, 'cluster'))
const clusterData = ref({ workers: [], metrics: {}, slots: {} })

const onlineWorkers = computed(() => (clusterData.value.workers ?? []).filter((w) => w.hasMetrics))

const workerTabLabel = (w) => {
  const pidStr = w.pid ? `:${w.pid}` : ''
  return `${w.lang}${pidStr}`
}

const selectWorker = (id) => {
  activeWorkerTab.value = id
}

const currentWorkerLabel = computed(() => {
  const w = onlineWorkers.value.find((w) => w.id === activeWorkerTab.value)
  return w ? workerTabLabel(w) : ''
})

const selectedWorkerLang = computed(() => {
  if (activeWorkerTab.value === 'cluster') return 'cluster'
  const w = onlineWorkers.value.find((w) => w.id === activeWorkerTab.value)
  return w?.lang ?? 'unknown'
})

const nestjsWorkerCount = computed(() => onlineWorkers.value.filter((w) => w.lang === 'nestjs').length)

const showNodeCard = computed(() => {
  if (activeWorkerTab.value === 'cluster') return nestjsWorkerCount.value > 0
  return selectedWorkerLang.value === 'nestjs'
})

// Heap/EL 指标块的统计范围说明
const nodeScopeLabel = computed(() =>
  activeWorkerTab.value === 'cluster' ? `NestJS ${nestjsWorkerCount.value} workers` : currentWorkerLabel.value,
)

const getWorkerMetric = (w, fn, fallback = '-') => {
  const m = clusterData.value.metrics?.[w.id]
  if (!m) return fallback
  try {
    return fn(m)
  } catch {
    return fallback
  }
}

const getWorkerMetricVal = (w, fn, fallback = 0) => {
  const m = clusterData.value.metrics?.[w.id]
  if (!m) return fallback
  try {
    return fn(m) ?? fallback
  } catch {
    return fallback
  }
}

// 聚合多 worker 指标
const aggregateMetrics = (workers, allMetrics) => {
  const mList = workers.map((w) => allMetrics[w.id]).filter(Boolean)
  if (mList.length === 0) return {}
  const count = mList.length
  const sum = (fn) => mList.reduce((s, m) => s + (fn(m) ?? 0), 0)
  const max = (fn) => Math.max(...mList.map(fn))
  const min = (fn) => Math.min(...mList.map(fn))

  const poolNames = new Set(mList.flatMap((m) => Object.keys(m.mysqlPools ?? {})))
  const pools = {}
  for (const name of poolNames) {
    pools[name] = { total: 0, free: 0, queued: 0, limit: 0 }
    for (const m of mList) {
      const p = m.mysqlPools?.[name]
      if (!p) continue
      pools[name].total += p.total
      pools[name].free += p.free
      pools[name].queued += p.queued
      pools[name].limit += p.limit
    }
  }

  return {
    memory: {
      rss: sum((m) => m.memory.rss),
      heapUsed: sum((m) => m.memory.heapUsed),
      heapTotal: sum((m) => m.memory.heapTotal),
      external: sum((m) => m.memory.external),
      arrayBuffers: sum((m) => m.memory.arrayBuffers),
      heapSizeLimit: sum((m) => m.memory.heapSizeLimit),
    },
    cpu: { percent: Math.round(sum((m) => m.cpu.percent) * 100) / 100 },
    uptime: min((m) => m.uptime),
    handles: sum((m) => m.handles),
    eventLoop: {
      mean: Math.round(sum((m) => m.eventLoop.mean) / count),
      p50: Math.round(sum((m) => m.eventLoop.p50) / count),
      p99: max((m) => m.eventLoop.p99),
      max: max((m) => m.eventLoop.max),
    },
    mysqlPools: pools,
    mysqlServer: mList.find((m) => m.mysqlServer)?.mysqlServer ?? null,
    redis: mList.find((m) => m.redis)?.redis ?? null,
    gc: {
      majorCount: sum((m) => m.gc.majorCount),
      minorCount: sum((m) => m.gc.minorCount),
      lastPauseMs: max((m) => m.gc.lastPauseMs),
      maxPauseMs: max((m) => m.gc.maxPauseMs),
      totalPauseMs: sum((m) => m.gc.totalPauseMs),
    },
  }
}

// pm: 根据当前 tab 返回对应数据
const pm = computed(() => {
  const cd = clusterData.value
  const workers = onlineWorkers.value

  if (workers.length === 0) return rawPm.value

  if (activeWorkerTab.value !== 'cluster') {
    const m = cd.metrics?.[activeWorkerTab.value]
    if (m) return m
  }

  const nestjsOnly = workers.filter((w) => w.lang === 'nestjs')
  return aggregateMetrics(nestjsOnly.length > 0 ? nestjsOnly : workers, cd.metrics ?? {})
})

// ========== 工具函数 ==========

const formatBytes = (bytes) => {
  if (bytes == null) return '-'
  if (bytes === 0) return '0 B'
  if (bytes >= 1073741824) return (bytes / 1073741824).toFixed(1) + ' GB'
  if (bytes >= 1048576) return (bytes / 1048576).toFixed(0) + ' MB'
  return (bytes / 1024).toFixed(0) + ' KB'
}

const formatUptime = (seconds) => {
  if (!seconds) return '-'
  const d = Math.floor(seconds / 86400)
  const h = Math.floor((seconds % 86400) / 3600)
  const m = Math.floor((seconds % 3600) / 60)
  if (d > 0) return `${d}天${h}时${m}分`
  if (h > 0) return `${h}时${m}分`
  return `${m}分`
}

const formatNumber = (num) => {
  if (!num) return 0
  if (num >= 1000000) return (num / 1000000).toFixed(2) + 'M'
  if (num >= 1000) return (num / 1000).toFixed(2) + 'K'
  return num
}

const clampPct = (value) => Math.max(0, Math.min(100, Number.isFinite(value) ? value : 0))

const meterClass = (pct) => (pct >= 80 ? 'bg-t-danger' : pct >= 60 ? 'bg-t-warning' : 'bg-t-primary')

const okBadgeClass = 'bg-green-500/15 text-green-600'
const scopeBadgeClass = computed(() =>
  server.value.mem?.scope === 'container' ? okBadgeClass : 'bg-t-surface-alt text-t-secondary',
)
const clickhouseBadgeClass = computed(() => (clickhouse.value.connected ? okBadgeClass : 'bg-red-500/15 text-red-500'))

// ========== 主机指标块 ==========

// 总占用 = 用户 + 系统, 与后端 free = 100 - used - sys 同口径
const cpuMeter = computed(() => {
  const user = Number(server.value.cpu?.used) || 0
  const sys = Number(server.value.cpu?.sys) || 0
  return { user, sys, total: (user + sys).toFixed(2) }
})

const memPct = computed(() => clampPct(Number(server.value.mem?.usage)))

const loadMeter = computed(() => {
  const la = server.value.node?.loadAvg ?? []
  return {
    values: la.length ? la.map((v) => v.toFixed(2)) : ['-', '-', '-'],
    valueClass: la[0] > 4 ? 'text-red-500' : la[0] > 2 ? 'text-orange-500' : 'text-t',
  }
})

const heapPct = computed(() => {
  const mem = pm.value.memory
  return mem?.heapSizeLimit ? clampPct(Math.round((mem.heapUsed / mem.heapSizeLimit) * 100)) : 0
})

const elP99 = computed(() => pm.value.eventLoop?.p99 ?? 0)
const elPct = computed(() => clampPct((elP99.value / 200) * 100))

// ========== Computed ==========

// Redis 命中率
const hitRate = computed(() => {
  const hits = redis.value.commandStats?.find((i) => i.name === '命中成功')?.value ?? 0
  const misses = redis.value.commandStats?.find((i) => i.name === '命中失败')?.value ?? 0
  const total = hits + misses
  return total === 0 ? '0.00' : ((hits / total) * 100).toFixed(2)
})

// 单实例运行状态
const runtimeItems = computed(() => {
  const p = pm.value
  return [
    { label: '进程CPU', value: p.cpu?.percent ?? '-', unit: '%', valueClass: 'text-blue-500' },
    { label: 'RSS', value: formatBytes(p.memory?.rss), valueClass: 'text-t' },
    { label: 'Node', value: server.value.node?.version ?? '-', valueClass: 'text-green-500' },
    { label: '运行时长', value: formatUptime(p.uptime), valueClass: 'text-blue-500' },
    { label: 'GC Major', value: p.gc?.majorCount ?? 0, valueClass: 'text-t' },
    { label: 'GC Minor', value: p.gc?.minorCount ?? 0, valueClass: 'text-t' },
    {
      label: 'GC最大暂停',
      value: p.gc?.maxPauseMs ?? 0,
      unit: 'ms',
      valueClass: p.gc?.maxPauseMs > 100 ? 'text-red-500' : 'text-t',
    },
    { label: 'GC总暂停', value: p.gc?.totalPauseMs ?? 0, unit: 'ms', valueClass: 'text-t' },
    {
      label: 'EL Max',
      value: p.eventLoop?.max ?? 0,
      unit: 'ms',
      valueClass: p.eventLoop?.max > 200 ? 'text-red-500' : p.eventLoop?.max > 50 ? 'text-orange-500' : 'text-t',
    },
    { label: 'Handles', value: p.handles ?? '-', valueClass: 'text-t' },
  ]
})

const nodeOnlyLabels = new Set(['Node', 'GC Major', 'GC Minor', 'GC最大暂停', 'GC总暂停', 'EL Max', 'Handles'])
const filteredRuntimeItems = computed(() => {
  if (selectedWorkerLang.value === 'nestjs') return runtimeItems.value
  return runtimeItems.value.filter((item) => !nodeOnlyLabels.has(item.label))
})

// MySQL 指标(版本/运行时间在面板头)
const mysqlItems = computed(() => {
  const m = mysql.value
  const s = pm.value.mysqlServer
  return [
    {
      label: '连接数',
      value: `${m.connections ?? 0}`,
      unit: `/ ${m.maxConnections ?? 0}`,
      valueClass: getConnectClass(m.connections, m.maxConnections),
    },
    { label: '运行线程', value: m.threadsRunning ?? 0, valueClass: 'text-t' },
    { label: '查询次数', value: formatNumber(m.queries), valueClass: 'text-blue-500' },
    {
      label: '慢查询',
      value: m.slowQueries ?? 0,
      valueClass: m.slowQueries > 0 ? 'text-red-500' : 'text-green-500',
    },
    { label: '表数量', value: m.tableCount ?? 0, valueClass: 'text-t' },
    {
      label: '异常连接',
      value: s?.abortedConnects ?? 0,
      valueClass: s?.abortedConnects > 0 ? 'text-red-500' : 'text-green-500',
    },
    {
      label: '异常断开',
      value: s?.abortedClients ?? 0,
      valueClass: s?.abortedClients > 0 ? 'text-red-500' : 'text-green-500',
    },
    {
      label: 'InnoDB行锁',
      value: s?.innodbRowLockWaits ?? 0,
      valueClass: s?.innodbRowLockWaits > 0 ? 'text-orange-500' : 'text-green-500',
    },
    { label: '行锁等待', value: s?.innodbRowLockTimeAvg ?? 0, unit: 'ms', valueClass: 'text-t' },
    {
      label: '缓冲池命中率',
      value: s?.bufferPoolHitRate ?? 0,
      unit: '%',
      valueClass:
        s?.bufferPoolHitRate < 90 ? 'text-red-500' : s?.bufferPoolHitRate < 95 ? 'text-orange-500' : 'text-green-500',
    },
    {
      label: '磁盘临时表',
      value: s?.tmpDiskTableRate ?? 0,
      unit: '%',
      valueClass:
        s?.tmpDiskTableRate > 25 ? 'text-red-500' : s?.tmpDiskTableRate > 10 ? 'text-orange-500' : 'text-green-500',
    },
  ]
})

const mysqlPoolNames = computed(() => Object.keys(pm.value.mysqlPools ?? {}))

const poolPct = (pool) => (pool.limit ? clampPct(Math.round(((pool.total - pool.free) / pool.limit) * 100)) : 0)

const poolTextClass = (pool) =>
  pool.queued > 0 ? 'text-red-500' : pool.free === 0 ? 'text-orange-500' : 'text-green-500'

// Redis 指标(版本/模式/运行时间在面板头)
const redisItems = computed(() => {
  const r = redis.value
  const rp = pm.value.redis
  const frag = rp?.fragmentationRatio ?? 0
  return [
    { label: '客户端数', value: r.info?.connected_clients, valueClass: 'text-t' },
    { label: '内存使用', value: r.info?.used_memory_human, valueClass: 'text-blue-500' },
    { label: 'Key数量', value: r.dbSize, valueClass: 'text-t' },
    { label: '命中率', value: hitRate.value, unit: '%', valueClass: getHitRateClass(hitRate.value) },
    { label: 'OPS/sec', value: formatNumber(rp?.opsPerSec), valueClass: 'text-blue-500' },
    { label: '峰值内存', value: formatBytes(rp?.usedMemoryPeak), valueClass: 'text-t' },
    {
      label: '碎片率',
      value: frag.toFixed(2),
      valueClass: frag > 2 ? 'text-red-500' : frag > 1.5 ? 'text-orange-500' : 'text-green-500',
    },
    {
      label: '阻塞客户端',
      value: rp?.blockedClients ?? 0,
      valueClass: rp?.blockedClients > 0 ? 'text-orange-500' : 'text-green-500',
    },
    { label: '网络入', value: r.info?.instantaneous_input_kbps ?? 0, unit: 'KB/s', valueClass: 'text-t' },
    { label: '网络出', value: r.info?.instantaneous_output_kbps ?? 0, unit: 'KB/s', valueClass: 'text-t' },
    {
      label: '最大内存',
      value: r.info?.maxmemory_human === '0B' ? '无限制' : r.info?.maxmemory_human,
      valueClass: 'text-t',
    },
    { label: 'AOF', value: r.info?.aof_enabled === '1' ? '开' : '关', valueClass: 'text-t' },
    { label: 'RDB 上次保存', value: r.info?.rdb_last_bgsave_status ?? '-', valueClass: 'text-t' },
    {
      label: '拒绝连接',
      value: rp?.rejectedConnections ?? 0,
      valueClass: rp?.rejectedConnections > 0 ? 'text-red-500' : 'text-green-500',
    },
  ]
})

// ClickHouse 容量指标(连接状态/版本/库/运行时间在面板头)
const clickhouseItems = computed(() => {
  const c = clickhouse.value
  return [
    { label: '表数量', value: c.tableCount ?? 0, valueClass: 'text-t' },
    { label: '总行数', value: formatNumber(c.totalRows), valueClass: 'text-blue-500' },
    { label: '磁盘占用', value: formatBytes(c.totalBytes), valueClass: 'text-purple-400' },
  ]
})

const tableBytesPct = (bytes) => {
  const total = clickhouse.value.totalBytes
  return total ? clampPct((bytes / total) * 100) : 0
}

// ========== 样式辅助 ==========

const getConnectClass = (current, max) => {
  if (!current || !max) return 'text-t'
  const ratio = current / max
  if (ratio >= 0.8) return 'text-red-500'
  if (ratio >= 0.6) return 'text-orange-500'
  return 'text-green-500'
}

const getHitRateClass = (rate) => {
  const num = parseFloat(rate)
  if (num >= 90) return 'text-green-500'
  if (num >= 70) return 'text-orange-500'
  return 'text-red-500'
}

// ========== 数据加载 ==========

const updateDashboard = createRealtimeUpdater()
const loadData = async () => {
  const res = await getDashboardApi()
  if (!res) return
  updateDashboard(() => {
    server.value = res.data.server ?? {}
    mysql.value = res.data.mysql ?? {}
    redis.value = res.data.redis ?? {}
    clickhouse.value = res.data.clickhouse ?? {}
    rawPm.value = res.data.process ?? {}
    if (res.data.cluster) clusterData.value = res.data.cluster
  })

  // 选中的 worker 已下线 → 回退集群
  if (activeWorkerTab.value !== 'cluster') {
    const stillOnline = onlineWorkers.value.some((w) => w.id === activeWorkerTab.value)
    if (!stillOnline) activeWorkerTab.value = 'cluster'
  }
}

// ========== 生命周期 ==========

watch(activeWorkerTab, () => storage.set(SysKeys.dashboardWorkerTab, activeWorkerTab.value))

let refreshTimer = null
// [人工决策-2026-08-06 22:30:09] 3s → 5s：本接口单次聚合 10 个子系统（server/mysql/redis/clickhouse/process/cluster），
// 多后端共库时每端各刷一份，负载按后端数放大。5s 对运维看板的观感差异可忽略，省掉 40% 轮询量。
const REFRESH_INTERVAL_MS = 5000
const startRefresh = () => {
  if (!refreshTimer) refreshTimer = setInterval(() => loadData().catch((e) => console.error(e)), REFRESH_INTERVAL_MS)
}
const stopRefresh = () => {
  if (refreshTimer) {
    clearInterval(refreshTimer)
    refreshTimer = null
  }
}

onMounted(() => {
  // 无 monitor:dashboard:query 权限：不拉取也不轮询运维数据（后端同样已挂守卫，前端这里避免无谓 403 + 显示欢迎态）
  if (hasDashboardPerm) {
    loadData()
    startRefresh()
  }
})

onUnmounted(() => stopRefresh())

// 无 monitor:dashboard:query 权限：keep-alive 重新激活也不轮询（与 onMounted 同门控，避免切回首页后持续 403）
onActivated(() => {
  if (hasDashboardPerm) startRefresh()
})
onDeactivated(() => stopRefresh())
</script>

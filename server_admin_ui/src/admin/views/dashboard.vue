<template>
  <div class="app-container">
    <!-- 首页仪表盘=运维监控数据，需 monitor:dashboard:query；无权限只显示欢迎态，不拉取不暴露 -->
    <template v-if="hasDashboardPerm">
    <!-- Worker Tab 切换 -->
    <div class="mb-4">
      <el-tabs v-model="activeWorkerTab">
        <el-tab-pane name="cluster">
          <template #label>
            集群
            <el-tag type="success" class="ml-1">{{ onlineWorkers.length }}</el-tag>
          </template>
        </el-tab-pane>
        <el-tab-pane v-for="w in onlineWorkers" :key="w.id" :name="w.id">
          <template #label>{{ workerTabLabel(w) }}</template>
        </el-tab-pane>
      </el-tabs>
    </div>

    <!-- Row 1: 实时仪表盘 -->
    <el-row :gutter="16" class="mb-4">
      <!-- CPU / 内存 -->
      <el-col :xs="24" :lg="8" class="mb-4 lg:mb-0">
        <el-card shadow="hover">
          <template #header>
            <div class="flex items-center gap-2 font-medium">
              <el-icon><Cpu /></el-icon>
              <span>CPU / 内存</span>
              <el-tag v-if="server.mem?.scope" :type="server.mem.scope === 'container' ? 'success' : 'info'">{{ server.mem.scope === 'container' ? '容器' : '整机' }}</el-tag>
            </div>
          </template>
          <div class="flex justify-between px-4">
            <div ref="cpuChartRef" class="h-40" style="width: 48%"></div>
            <div ref="memChartRef" class="h-40" style="width: 48%"></div>
          </div>
          <div class="text-center text-sm text-t-secondary mt-2">
            <div class="mb-1">{{ server.cpu?.brand }}</div>
            <span><span class="font-semibold font-mono">{{ server.cpu?.physicalCores }}</span><span class="text-sm text-t-muted ml-0.5">核</span></span>
            <span class="mx-2">/</span>
            <span><span class="font-semibold font-mono">{{ server.cpu?.cpuNum }}</span><span class="text-sm text-t-muted ml-0.5">线程</span></span>
            <span class="mx-4">内存 <span class="font-semibold font-mono">{{ server.mem?.total }}</span><span class="text-sm text-t-muted ml-0.5">G</span></span>
          </div>
          <div class="text-center text-sm text-t-muted mt-1">
            用户 <span class="font-mono">{{ server.cpu?.used }}%</span>
            <span class="mx-1">/</span>
            系统 <span class="font-mono">{{ server.cpu?.sys }}%</span>
          </div>
        </el-card>
      </el-col>
      <!-- NestJS 进程 (仅 NestJS worker 或集群模式显示) -->
      <el-col v-if="showNodeCard" :xs="24" :lg="8" class="mb-4 lg:mb-0">
        <el-card shadow="hover">
          <template #header>
            <div class="flex items-center gap-2 font-medium">
              <el-icon><DataLine /></el-icon>
              <span>NestJS 进程</span>
              <el-tag v-if="activeWorkerTab === 'cluster'" type="info">{{ nestjsWorkerCount }} workers</el-tag>
              <el-tag v-else>{{ currentWorkerLabel }}</el-tag>
            </div>
          </template>
          <div class="flex justify-between px-4">
            <div ref="heapChartRef" class="h-40" style="width: 48%"></div>
            <div ref="elChartRef" class="h-40" style="width: 48%"></div>
          </div>
          <div class="text-center text-sm text-t-secondary mt-2">
            Heap <span class="font-semibold font-mono">{{ formatBytes(pm.memory?.heapUsed) }}</span>
            <span class="text-sm text-t-muted"> / {{ formatBytes(pm.memory?.heapSizeLimit) }}</span>
            <span class="mx-3">RSS <span class="font-semibold font-mono">{{ formatBytes(pm.memory?.rss) }}</span></span>
          </div>
          <div class="text-center text-sm text-t-muted mt-1">
            External <span class="font-mono">{{ formatBytes(pm.memory?.external) }}</span>
            <span class="mx-1">/</span>
            ArrayBuffers <span class="font-mono">{{ formatBytes(pm.memory?.arrayBuffers) }}</span>
          </div>
          <div class="text-center text-sm text-t-muted mt-1">
            EL mean <span class="font-mono">{{ pm.eventLoop?.mean ?? 0 }}</span>ms
            <span class="mx-1">/</span>
            p50 <span class="font-mono">{{ pm.eventLoop?.p50 ?? 0 }}</span>ms
            <span class="mx-1">/</span>
            max <span class="font-mono" :class="pm.eventLoop?.max > 200 ? 'text-red-500' : ''">{{ pm.eventLoop?.max ?? 0 }}</span>ms
          </div>
        </el-card>
      </el-col>
      <!-- 运行状态 -->
      <el-col :xs="24" :lg="showNodeCard ? 8 : 16">
        <el-card shadow="hover">
          <template #header>
            <div class="flex items-center gap-2 font-medium">
              <el-icon><Odometer /></el-icon>
              <span>运行状态</span>
            </div>
          </template>
          <!-- 集群模式: 每个 worker 独立卡片 -->
          <div v-if="activeWorkerTab === 'cluster'" class="grid grid-cols-1 gap-3" :class="showNodeCard ? '' : 'lg:grid-cols-2'">
            <div v-for="w in onlineWorkers" :key="w.id"
              class="border rounded p-3 border-[var(--t-border)] cursor-pointer hover:border-blue-400 transition-colors"
              @click="activeWorkerTab = w.id">
              <div class="flex items-center gap-2 mb-2">
                <span class="inline-block w-2 h-2 rounded-full bg-green-500" />
                <span class="font-bold text-sm">{{ workerTabLabel(w) }}</span>
                <span class="text-sm text-t-muted ml-auto">{{ getWorkerMetric(w, m => formatUptime(m.uptime)) }}</span>
              </div>
              <div class="grid grid-cols-2 gap-x-4 gap-y-1 text-sm">
                <span class="text-t-secondary">CPU</span>
                <span class="font-mono text-right">{{ getWorkerMetric(w, m => m.cpu.percent + '%') }}</span>
                <span class="text-t-secondary">RSS</span>
                <span class="font-mono text-right">{{ getWorkerMetric(w, m => formatBytes(m.memory?.rss)) }}</span>
                <template v-if="w.lang === 'nestjs'">
                  <span class="text-t-secondary">Heap</span>
                  <span class="font-mono text-right">{{ getWorkerMetric(w, m => formatBytes(m.memory?.heapUsed)) }}</span>
                  <span class="text-t-secondary">EL P99</span>
                  <span class="font-mono text-right" :class="getWorkerMetricVal(w, m => m.eventLoop?.p99) > 50 ? 'text-red-500' : ''">{{ getWorkerMetric(w, m => (m.eventLoop?.p99 ?? 0) + 'ms') }}</span>
                  <span class="text-t-secondary">GC Max</span>
                  <span class="font-mono text-right">{{ getWorkerMetric(w, m => (m.gc?.maxPauseMs ?? 0) + 'ms') }}</span>
                </template>
              </div>
            </div>
          </div>
          <!-- 单 worker 模式: 详细指标 -->
          <div v-else class="grid grid-cols-2 gap-3">
            <div v-for="item in filteredRuntimeItems" :key="item.label" class="flex justify-between py-2 border-0 border-b border-dashed border-[var(--t-border)]">
              <span class="text-t-secondary text-sm flex items-center gap-1">
                <el-icon :class="item.iconColor"><component :is="item.icon" /></el-icon>{{ item.label }}
              </span>
              <span class="text-sm font-medium" :class="item.valueClass">
                <span class="font-semibold font-mono text-base">{{ item.value }}</span>
                <span v-if="item.unit" class="text-sm text-t-muted ml-0.5">{{ item.unit }}</span>
              </span>
            </div>
          </div>
        </el-card>
      </el-col>
    </el-row>

    <!-- Row 2: 数据库监控 -->
    <el-row :gutter="16" class="mb-4">
      <!-- MySQL 增强 -->
      <el-col :xs="24" :lg="12" class="mb-4 lg:mb-0">
        <el-card shadow="hover">
          <template #header>
            <div class="flex items-center gap-2 font-medium">
              <el-icon><Coin /></el-icon>
              <span>MySQL</span>
            </div>
          </template>
          <div class="grid grid-cols-2 gap-3">
            <div v-for="item in mysqlItems" :key="item.label" class="flex justify-between py-2 border-0 border-b border-dashed border-[var(--t-border)]">
              <span class="text-t-secondary text-sm flex items-center gap-1">
                <el-icon :class="item.iconColor"><component :is="item.icon" /></el-icon>{{ item.label }}
              </span>
              <span class="text-sm font-medium" :class="item.valueClass">
                <span class="font-semibold font-mono text-base">{{ item.value }}</span>
                <span v-if="item.unit" class="text-sm text-t-muted ml-0.5">{{ item.unit }}</span>
              </span>
            </div>
            <!-- 连接池（4池） -->
            <div v-for="(pool, name) in pm.mysqlPools" :key="name" class="col-span-2 py-2 border-0 border-b border-dashed border-[var(--t-border)]">
              <div class="flex justify-between text-sm mb-1">
                <span class="text-t-secondary flex items-center gap-1">
                  <el-icon class="text-teal-400"><DataLine /></el-icon>{{ name }}池
                </span>
                <span class="font-mono text-sm">
                  <span class="font-semibold" :class="pool.queued > 0 ? 'text-red-500' : pool.free === 0 ? 'text-orange-500' : 'text-green-500'">{{ pool.total - pool.free }}</span>
                  <span class="text-sm text-t-muted"> / {{ pool.limit }}</span>
                  <span v-if="pool.queued > 0" class="text-red-500 text-sm ml-1">等待: {{ pool.queued }}</span>
                </span>
              </div>
              <el-progress :percentage="pool.limit ? Math.round((pool.total - pool.free) / pool.limit * 100) : 0" :stroke-width="8" :show-text="false" :color="pool.free === 0 ? '#f56c6c' : '#409eff'" />
            </div>
          </div>
        </el-card>
      </el-col>
      <!-- Redis 增强 -->
      <el-col :xs="24" :lg="12">
        <el-card shadow="hover">
          <template #header>
            <div class="flex items-center gap-2 font-medium">
              <el-icon><Box /></el-icon>
              <span>Redis</span>
            </div>
          </template>
          <div class="grid grid-cols-2 gap-3">
            <div v-for="item in redisItems" :key="item.label" class="flex justify-between py-2 border-0 border-b border-dashed border-[var(--t-border)]">
              <span class="text-t-secondary text-sm flex items-center gap-1">
                <el-icon :class="item.iconColor"><component :is="item.icon" /></el-icon>{{ item.label }}
              </span>
              <span class="text-sm font-medium" :class="item.valueClass">
                <span class="font-semibold font-mono text-base">{{ item.value }}</span>
                <span v-if="item.unit" class="text-sm text-t-muted ml-0.5">{{ item.unit }}</span>
              </span>
            </div>
          </div>
        </el-card>
      </el-col>
    </el-row>

    <!-- Row: ClickHouse -->
    <el-row :gutter="16" class="mb-4">
      <el-col :xs="24" :lg="24">
        <el-card shadow="hover">
          <template #header>
            <div class="flex items-center gap-2 font-medium">
              <el-icon><DataLine /></el-icon>
              <span>ClickHouse</span>
              <el-tag v-if="clickhouse.connected === false" type="danger">不可用</el-tag>
            </div>
          </template>
          <div class="grid grid-cols-2 md:grid-cols-4 gap-3">
            <div v-for="item in clickhouseItems" :key="item.label" class="flex justify-between py-2 border-0 border-b border-dashed border-[var(--t-border)]">
              <span class="text-t-secondary text-sm flex items-center gap-1">
                <el-icon :class="item.iconColor"><component :is="item.icon" /></el-icon>{{ item.label }}
              </span>
              <span class="text-sm font-medium" :class="item.valueClass">
                <span class="font-semibold font-mono text-base">{{ item.value }}</span>
                <span v-if="item.unit" class="text-sm text-t-muted ml-0.5">{{ item.unit }}</span>
              </span>
            </div>
          </div>
          <div v-if="clickhouse.topTables?.length" class="mt-4">
            <div class="text-sm text-t-muted mb-2">占用最大的表</div>
            <div v-for="t in clickhouse.topTables" :key="t.tableName" class="flex justify-between py-1.5 border-0 border-b border-dashed border-[var(--t-border)]">
              <span class="text-t-secondary text-sm font-mono truncate">{{ t.tableName }}</span>
              <span class="text-sm whitespace-nowrap ml-2">
                <span class="font-mono text-t">{{ formatNumber(t.rows) }}</span>
                <span class="text-sm text-t-muted mx-1">行</span>
                <span class="font-mono font-semibold text-purple-400">{{ formatBytes(t.bytes) }}</span>
              </span>
            </div>
          </div>
        </el-card>
      </el-col>
    </el-row>

    <!-- Row 3: 系统信息 -->
    <el-row :gutter="16">
      <el-col :xs="24" :lg="12" class="mb-4 lg:mb-0">
        <el-card shadow="hover">
          <template #header>
            <div class="flex items-center gap-2 font-medium">
              <el-icon><Platform /></el-icon>
              <span>服务器信息</span>
            </div>
          </template>
          <div class="flex flex-col">
            <div class="flex py-2.5 border-0 border-b border-dashed border-[var(--t-border)]">
              <span class="w-24 text-t-secondary text-sm flex items-center gap-1"><el-icon class="text-blue-400"><Monitor /></el-icon>服务器名称</span>
              <span class="flex-1 text-t text-sm">{{ server.sys?.computerName }}</span>
            </div>
            <div class="flex py-2.5 border-0 border-b border-dashed border-[var(--t-border)]">
              <span class="w-24 text-t-secondary text-sm flex items-center gap-1"><el-icon class="text-green-500"><Position /></el-icon>服务器IP</span>
              <span class="flex-1 text-t text-sm font-mono">{{ server.sys?.computerIp }}</span>
            </div>
            <div class="flex py-2.5 border-0 border-b border-dashed border-[var(--t-border)]">
              <span class="w-24 text-t-secondary text-sm flex items-center gap-1"><el-icon class="text-purple-400"><Platform /></el-icon>操作系统</span>
              <span class="flex-1 text-t text-sm">{{ server.sys?.osName }}</span>
            </div>
            <div class="flex py-2.5 border-0 border-b border-dashed border-[var(--t-border)]">
              <span class="w-24 text-t-secondary text-sm flex items-center gap-1"><el-icon class="text-cyan-400"><Cpu /></el-icon>系统架构</span>
              <span class="flex-1 text-t text-sm">{{ server.sys?.osArch }}</span>
            </div>
          </div>
        </el-card>
      </el-col>
      <el-col :xs="24" :lg="12">
        <el-card shadow="hover">
          <template #header>
            <div class="flex items-center gap-2 font-medium">
              <el-icon><FolderOpened /></el-icon>
              <span>磁盘状态</span>
            </div>
          </template>
          <el-table :data="server.sysFiles" stripe>
            <el-table-column prop="dirName" label="盘符路径" />
            <el-table-column prop="sysTypeName" label="文件系统" />
            <el-table-column prop="typeName" label="盘符类型" />
            <el-table-column prop="total" label="总大小">
              <template #default="{ row }"><span class="font-mono">{{ row.total }}</span> <span class="text-sm text-t-muted">GB</span></template>
            </el-table-column>
            <el-table-column prop="free" label="可用大小">
              <template #default="{ row }"><span class="font-mono text-green-500">{{ row.free }}</span> <span class="text-sm text-t-muted">GB</span></template>
            </el-table-column>
            <el-table-column prop="used" label="已用大小">
              <template #default="{ row }"><span class="font-mono text-blue-500">{{ row.used }}</span> <span class="text-sm text-t-muted">GB</span></template>
            </el-table-column>
            <el-table-column prop="usage" label="已用百分比">
              <template #default="{ row }">
                <el-progress :percentage="Number(row.usage)" :color="row.usage > 80 ? '#f56c6c' : '#409eff'" :stroke-width="12" />
              </template>
            </el-table-column>
          </el-table>
        </el-card>
      </el-col>
    </el-row>
    </template>
    <el-empty v-else :image-size="120" description="欢迎使用，当前账号无监控查看权限" />

    <!-- 右下角 Build Info -->
    <div class="fixed bottom-4 right-4 z-50 bg-gradient-to-br from-slate-700 to-blue-500 text-white p-3 rounded-md shadow-lg min-w-48">
      <div class="text-sm leading-6">
        <p class="m-0 overflow-hidden text-ellipsis whitespace-nowrap">Version: {{ buildVersion }}</p>
        <p class="m-0 overflow-hidden text-ellipsis whitespace-nowrap">Build Time: {{ buildTime }}</p>
        <p class="m-0 overflow-hidden text-ellipsis whitespace-nowrap">Build Hash: {{ buildHash }}</p>
      </div>
    </div>
  </div>
</template>

<script setup name="Dashboard">
import { ref, watch, onMounted, computed, onUnmounted, onActivated, onDeactivated, markRaw, nextTick } from 'vue'
import { Cpu, Coin, Box, Platform, FolderOpened, Timer, Connection, Operation, Search, Grid, Monitor, User, Key, Aim, InfoFilled, WarnTriangleFilled, Position, DataLine, Odometer, Lock, CircleCloseFilled, Warning, Refresh } from '@element-plus/icons-vue'

import { echarts, getChartColors, chartDarkMode } from '@/shared/libs/echarts.js'
import { getDashboardApi } from '@/admin/libs/http_api.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'
import { hasPermiOr } from '@/admin/libs/permission.js'

const buildVersion = ref('Loading...')
const buildTime = ref('Loading...')
// 首页仪表盘暴露运维监控数据（server/mysql/redis/host/进程），需 monitor:dashboard:query；无权限则不拉取、显示欢迎态
const hasDashboardPerm = hasPermiOr(['monitor:dashboard:query'])
const buildHash = ref('Loading...')
const server = ref({})
const mysql = ref({})
const redis = ref({})
const clickhouse = ref({})
const rawPm = ref({}) // 当前 worker 实时 processMetrics（fallback）

// ========== Worker Tab 切换 ==========

const activeWorkerTab = ref(storage.get(SysKeys.dashboardWorkerTab, 'cluster'))
const clusterData = ref({ workers: [], metrics: {}, slots: {} })

const onlineWorkers = computed(() => (clusterData.value.workers ?? []).filter(w => w.hasMetrics))

const workerTabLabel = (w) => {
  const pidStr = w.pid ? `:${w.pid}` : ''
  return `${w.lang}${pidStr}`
}

const currentWorkerLabel = computed(() => {
  const w = onlineWorkers.value.find(w => w.id === activeWorkerTab.value)
  return w ? workerTabLabel(w) : ''
})

const selectedWorkerLang = computed(() => {
  if (activeWorkerTab.value === 'cluster') return 'cluster'
  const w = onlineWorkers.value.find(w => w.id === activeWorkerTab.value)
  return w?.lang ?? 'unknown'
})

const showNodeCard = computed(() => {
  if (activeWorkerTab.value === 'cluster') return nestjsWorkerCount.value > 0
  return selectedWorkerLang.value === 'nestjs'
})

const nestjsWorkerCount = computed(() => onlineWorkers.value.filter(w => w.lang === 'nestjs').length)

const getWorkerMetric = (w, fn, fallback = '-') => {
  const m = clusterData.value.metrics?.[w.id]
  if (!m) return fallback
  try { return fn(m) } catch { return fallback }
}

const getWorkerMetricVal = (w, fn, fallback = 0) => {
  const m = clusterData.value.metrics?.[w.id]
  if (!m) return fallback
  try { return fn(m) ?? fallback } catch { return fallback }
}

// 聚合多 worker 指标
const aggregateMetrics = (workers, allMetrics) => {
  const mList = workers.map(w => allMetrics[w.id]).filter(Boolean)
  if (mList.length === 0) return {}
  const count = mList.length
  const sum = (fn) => mList.reduce((s, m) => s + (fn(m) ?? 0), 0)
  const max = (fn) => Math.max(...mList.map(fn))
  const min = (fn) => Math.min(...mList.map(fn))

  const poolNames = new Set(mList.flatMap(m => Object.keys(m.mysqlPools ?? {})))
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
      rss: sum(m => m.memory.rss), heapUsed: sum(m => m.memory.heapUsed), heapTotal: sum(m => m.memory.heapTotal),
      external: sum(m => m.memory.external), arrayBuffers: sum(m => m.memory.arrayBuffers), heapSizeLimit: sum(m => m.memory.heapSizeLimit),
    },
    cpu: { percent: Math.round(sum(m => m.cpu.percent) * 100) / 100 },
    uptime: min(m => m.uptime),
    handles: sum(m => m.handles),
    eventLoop: {
      mean: Math.round(sum(m => m.eventLoop.mean) / count), p50: Math.round(sum(m => m.eventLoop.p50) / count),
      p99: max(m => m.eventLoop.p99), max: max(m => m.eventLoop.max),
    },
    mysqlPools: pools,
    mysqlServer: mList.find(m => m.mysqlServer)?.mysqlServer ?? null,
    redis: mList.find(m => m.redis)?.redis ?? null,
    gc: {
      majorCount: sum(m => m.gc.majorCount), minorCount: sum(m => m.gc.minorCount),
      lastPauseMs: max(m => m.gc.lastPauseMs), maxPauseMs: max(m => m.gc.maxPauseMs), totalPauseMs: sum(m => m.gc.totalPauseMs),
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

  const nestjsOnly = workers.filter(w => w.lang === 'nestjs')
  return aggregateMetrics(nestjsOnly.length > 0 ? nestjsOnly : workers, cd.metrics ?? {})
})

const cpuChartRef = ref(null)
const memChartRef = ref(null)
const heapChartRef = ref(null)
const elChartRef = ref(null)
let cpuChartInstance = null
let memChartInstance = null
let heapChartInstance = null
let elChartInstance = null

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

// ========== Computed ==========

// Redis 命中率
const hitRate = computed(() => {
  const hits = redis.value.commandStats?.find(i => i.name === '命中成功')?.value ?? 0
  const misses = redis.value.commandStats?.find(i => i.name === '命中失败')?.value ?? 0
  const total = hits + misses
  return total === 0 ? '0.00' : ((hits / total) * 100).toFixed(2)
})

// 运行状态卡片数据
const runtimeItems = computed(() => {
  const p = pm.value
  const la = server.value.node?.loadAvg
  const laStr = la ? la.map(v => v.toFixed(2)).join(' / ') : '-'
  return [
    { label: '进程CPU', icon: markRaw(Cpu), iconColor: 'text-blue-500', value: p.cpu?.percent ?? '-', unit: '%', valueClass: 'text-blue-500' },
    { label: 'RSS', icon: markRaw(Coin), iconColor: 'text-purple-400', value: formatBytes(p.memory?.rss), valueClass: 'text-t' },
    { label: 'Node', icon: markRaw(InfoFilled), iconColor: 'text-green-500', value: server.value.node?.version ?? '-', valueClass: 'text-green-500' },
    { label: '运行时长', icon: markRaw(Timer), iconColor: 'text-blue-400', value: formatUptime(p.uptime), valueClass: 'text-blue-500' },
    { label: 'Load 1/5/15', icon: markRaw(Odometer), iconColor: 'text-blue-400', value: laStr, valueClass: la?.[0] > 4 ? 'text-red-500' : la?.[0] > 2 ? 'text-orange-500' : 'text-t' },
    { label: 'GC Major', icon: markRaw(Refresh), iconColor: 'text-orange-400', value: p.gc?.majorCount ?? 0, valueClass: 'text-t' },
    { label: 'GC Minor', icon: markRaw(Refresh), iconColor: 'text-cyan-400', value: p.gc?.minorCount ?? 0, valueClass: 'text-t' },
    { label: 'GC最大暂停', icon: markRaw(WarnTriangleFilled), iconColor: 'text-orange-400', value: p.gc?.maxPauseMs ?? 0, unit: 'ms', valueClass: p.gc?.maxPauseMs > 100 ? 'text-red-500' : 'text-t' },
    { label: 'GC总暂停', icon: markRaw(Timer), iconColor: 'text-orange-400', value: p.gc?.totalPauseMs ?? 0, unit: 'ms', valueClass: 'text-t' },
    { label: 'EL Max', icon: markRaw(WarnTriangleFilled), iconColor: 'text-red-400', value: p.eventLoop?.max ?? 0, unit: 'ms', valueClass: p.eventLoop?.max > 200 ? 'text-red-500' : p.eventLoop?.max > 50 ? 'text-orange-500' : 'text-t' },
    { label: 'Handles', icon: markRaw(Connection), iconColor: 'text-teal-400', value: p.handles ?? '-', valueClass: 'text-t' },
  ]
})

const hostLevelLabels = new Set(['Load 1/5/15'])
const nodeOnlyLabels = new Set(['Node', 'GC Major', 'GC Minor', 'GC最大暂停', 'GC总暂停', 'EL Max', 'Handles'])
const filteredRuntimeItems = computed(() => {
  const isNestjs = selectedWorkerLang.value === 'nestjs'
  return runtimeItems.value.filter(item => {
    if (hostLevelLabels.has(item.label)) return false
    if (!isNestjs && nodeOnlyLabels.has(item.label)) return false
    return true
  })
})

// ClickHouse 卡片数据
const clickhouseItems = computed(() => {
  const c = clickhouse.value
  return [
    { label: '连接状态', icon: markRaw(Connection), iconColor: c.connected ? 'text-green-500' : 'text-red-400', value: c.connected ? '正常' : '不可用', valueClass: c.connected ? 'text-green-500' : 'text-red-500' },
    { label: '版本', icon: markRaw(InfoFilled), iconColor: 'text-blue-400', value: c.version || '-', valueClass: 'text-t' },
    { label: '数据库', icon: markRaw(Coin), iconColor: 'text-indigo-400', value: c.database || '-', valueClass: 'text-t' },
    { label: '运行时间', icon: markRaw(Timer), iconColor: 'text-green-500', value: c.uptime || '-', valueClass: 'text-green-500' },
    { label: '表数量', icon: markRaw(Grid), iconColor: 'text-cyan-400', value: c.tableCount ?? 0, valueClass: 'text-t' },
    { label: '总行数', icon: markRaw(DataLine), iconColor: 'text-blue-500', value: formatNumber(c.totalRows), valueClass: 'text-blue-500' },
    { label: '磁盘占用', icon: markRaw(Coin), iconColor: 'text-purple-400', value: formatBytes(c.totalBytes), valueClass: 'text-t' },
  ]
})

// MySQL 卡片数据
const mysqlItems = computed(() => {
  const m = mysql.value
  const s = pm.value.mysqlServer
  return [
    { label: '版本', icon: markRaw(InfoFilled), iconColor: 'text-blue-400', value: m.version, valueClass: 'text-t' },
    { label: '运行时间', icon: markRaw(Timer), iconColor: 'text-green-500', value: m.uptime, valueClass: 'text-green-500' },
    { label: '连接数', icon: markRaw(Connection), iconColor: 'text-purple-400', value: `${m.connections ?? 0}`, unit: `/ ${m.maxConnections ?? 0}`, valueClass: getConnectClass(m.connections, m.maxConnections) },
    { label: '运行线程', icon: markRaw(Operation), iconColor: 'text-cyan-400', value: m.threadsRunning ?? 0, valueClass: 'text-t' },
    { label: '查询次数', icon: markRaw(Search), iconColor: 'text-blue-500', value: formatNumber(m.queries), valueClass: 'text-blue-500' },
    { label: '慢查询', icon: markRaw(WarnTriangleFilled), iconColor: 'text-orange-400', value: m.slowQueries ?? 0, valueClass: m.slowQueries > 0 ? 'text-red-500' : 'text-green-500' },
    { label: '表数量', icon: markRaw(Grid), iconColor: 'text-indigo-400', value: m.tableCount ?? 0, valueClass: 'text-t' },
    { label: '异常连接', icon: markRaw(CircleCloseFilled), iconColor: 'text-red-400', value: s?.abortedConnects ?? 0, valueClass: s?.abortedConnects > 0 ? 'text-red-500' : 'text-green-500' },
    { label: '异常断开', icon: markRaw(CircleCloseFilled), iconColor: 'text-red-400', value: s?.abortedClients ?? 0, valueClass: s?.abortedClients > 0 ? 'text-red-500' : 'text-green-500' },
    { label: 'InnoDB行锁', icon: markRaw(Lock), iconColor: 'text-orange-500', value: s?.innodbRowLockWaits ?? 0, valueClass: s?.innodbRowLockWaits > 0 ? 'text-orange-500' : 'text-green-500' },
    { label: '行锁等待', icon: markRaw(Lock), iconColor: 'text-orange-500', value: s?.innodbRowLockTimeAvg ?? 0, unit: 'ms', valueClass: 'text-t' },
    { label: '缓冲池命中率', icon: markRaw(Aim), iconColor: 'text-green-500', value: s?.bufferPoolHitRate ?? 0, unit: '%', valueClass: s?.bufferPoolHitRate < 90 ? 'text-red-500' : s?.bufferPoolHitRate < 95 ? 'text-orange-500' : 'text-green-500' },
    { label: '磁盘临时表', icon: markRaw(Warning), iconColor: 'text-orange-400', value: s?.tmpDiskTableRate ?? 0, unit: '%', valueClass: s?.tmpDiskTableRate > 25 ? 'text-red-500' : s?.tmpDiskTableRate > 10 ? 'text-orange-500' : 'text-green-500' },
  ]
})

// Redis 卡片数据
const redisItems = computed(() => {
  const r = redis.value
  const rp = pm.value.redis
  const frag = rp?.fragmentationRatio ?? 0
  return [
    { label: '版本', icon: markRaw(InfoFilled), iconColor: 'text-blue-400', value: r.info?.redis_version, valueClass: 'text-t' },
    { label: '运行模式', icon: markRaw(Monitor), iconColor: 'text-purple-400', value: r.info?.redis_mode === 'standalone' ? '单机' : '集群', valueClass: 'text-t' },
    { label: '运行时间', icon: markRaw(Timer), iconColor: 'text-green-500', value: r.info?.uptime_in_days, unit: '天', valueClass: 'text-green-500' },
    { label: '客户端数', icon: markRaw(User), iconColor: 'text-cyan-400', value: r.info?.connected_clients, valueClass: 'text-t' },
    { label: '内存使用', icon: markRaw(Coin), iconColor: 'text-blue-500', value: r.info?.used_memory_human, valueClass: 'text-blue-500' },
    { label: 'Key数量', icon: markRaw(Key), iconColor: 'text-indigo-400', value: r.dbSize, valueClass: 'text-t' },
    { label: '命中率', icon: markRaw(Aim), iconColor: 'text-orange-400', value: hitRate.value, unit: '%', valueClass: getHitRateClass(hitRate.value) },
    { label: 'OPS/sec', icon: markRaw(Odometer), iconColor: 'text-blue-500', value: formatNumber(rp?.opsPerSec), valueClass: 'text-blue-500' },
    { label: '峰值内存', icon: markRaw(DataLine), iconColor: 'text-purple-400', value: formatBytes(rp?.usedMemoryPeak), valueClass: 'text-t' },
    { label: '碎片率', icon: markRaw(Warning), iconColor: 'text-orange-400', value: frag.toFixed(2), valueClass: frag > 2 ? 'text-red-500' : frag > 1.5 ? 'text-orange-500' : 'text-green-500' },
    { label: '阻塞客户端', icon: markRaw(Warning), iconColor: 'text-red-400', value: rp?.blockedClients ?? 0, valueClass: rp?.blockedClients > 0 ? 'text-orange-500' : 'text-green-500' },
    { label: '网络入', icon: markRaw(DataLine), iconColor: 'text-cyan-400', value: r.info?.instantaneous_input_kbps ?? 0, unit: 'KB/s', valueClass: 'text-t' },
    { label: '网络出', icon: markRaw(DataLine), iconColor: 'text-cyan-400', value: r.info?.instantaneous_output_kbps ?? 0, unit: 'KB/s', valueClass: 'text-t' },
    { label: '最大内存', icon: markRaw(Coin), iconColor: 'text-purple-400', value: r.info?.maxmemory_human === '0B' ? '无限制' : r.info?.maxmemory_human, valueClass: 'text-t' },
    { label: '持久化', icon: markRaw(FolderOpened), iconColor: 'text-green-500', value: `AOF:${r.info?.aof_enabled === '1' ? '开' : '关'} RDB:${r.info?.rdb_last_bgsave_status ?? '-'}`, valueClass: 'text-t' },
    { label: '拒绝连接', icon: markRaw(CircleCloseFilled), iconColor: 'text-red-400', value: rp?.rejectedConnections ?? 0, valueClass: rp?.rejectedConnections > 0 ? 'text-red-500' : 'text-green-500' },
  ]
})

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

// ========== 仪表盘图表 ==========

const initGauge = (chartRef, instance, { value, name, color, max = 100, formatter = '{value}%', bands }) => {
  if (!chartRef.value) return instance
  // 容器尺寸为 0 时跳过初始化，等待 rAF 重试
  if (!instance && (!chartRef.value.clientWidth || !chartRef.value.clientHeight)) return null
  if (!instance) instance = echarts.init(chartRef.value)
  const colors = getChartColors()
  const defaultBands = [[0.3, '#67e0e3'], [0.7, '#37a2da'], [1, '#fd666d']]
  instance.setOption({
    series: [{
      type: 'gauge', radius: '75%', center: ['50%', '60%'], startAngle: 200, endAngle: -20,
      min: 0, max, splitNumber: 10,
      itemStyle: { color },
      progress: { show: true, width: 30 },
      pointer: { show: true, length: '60%', width: 8, itemStyle: { color } },
      axisLine: { lineStyle: { width: 30, color: bands ?? defaultBands } },
      axisTick: { distance: -45, splitNumber: 5, lineStyle: { width: 2, color: colors.textColor } },
      splitLine: { distance: -52, length: 14, lineStyle: { width: 3, color: colors.textColor } },
      axisLabel: { distance: -15, color: colors.textColor, fontSize: 11 },
      anchor: { show: true, size: 20, itemStyle: { color } },
      title: { offsetCenter: [0, '80%'], fontSize: 14, color: colors.textColor },
      detail: { valueAnimation: true, offsetCenter: [0, '50%'], fontSize: 24, fontWeight: 'bold', formatter, color: 'inherit' },
      data: [{ value, name }],
    }],
  })
  return instance
}

let renderRetries = 0

const renderCharts = () => {
  const cpuUsed = Number(server.value.cpu?.used) || 0
  const memUsage = Number(server.value.mem?.usage) || 0
  const heapPercent = pm.value.memory?.heapSizeLimit ? Math.round(pm.value.memory.heapUsed / pm.value.memory.heapSizeLimit * 100) : 0
  const elP99 = pm.value.eventLoop?.p99 ?? 0

  cpuChartInstance = initGauge(cpuChartRef, cpuChartInstance, { value: cpuUsed, name: 'CPU', color: '#5470c6' })
  memChartInstance = initGauge(memChartRef, memChartInstance, { value: memUsage, name: '内存', color: '#91cc75' })
  heapChartInstance = initGauge(heapChartRef, heapChartInstance, { value: heapPercent, name: 'Heap', color: '#fc8452' })
  elChartInstance = initGauge(elChartRef, elChartInstance, {
    value: elP99, name: 'EL P99', color: '#ee6666', max: 200, formatter: '{value}ms',
    bands: [[0.1, '#67e0e3'], [0.4, '#37a2da'], [1, '#fd666d']],
  })

  // 有实例未初始化成功（容器尺寸为 0），rAF 重试（最多 20 次，覆盖 0.2s 路由过渡）
  if ((!cpuChartInstance || !memChartInstance || !heapChartInstance || !elChartInstance) && renderRetries++ < 20) {
    requestAnimationFrame(renderCharts)
    return
  }
  renderRetries = 0
}

// ========== 数据加载 ==========

const parseBuildField = (text, key) => {
  const line = text.split('\n').find((l) => l.startsWith(key + ':'))
  return line ? line.slice(key.length + 1).trim() : null
}

const loadBuildInfo = () => {
  fetch('/build-info.txt')
    .then((response) => response.text())
    .then((text) => {
      buildVersion.value = parseBuildField(text, 'Version') || '-'
      buildTime.value = parseBuildField(text, 'Build Time') || '-'
      buildHash.value = parseBuildField(text, 'Build Hash') || '-'
    })
    .catch(() => {
      buildVersion.value = 'Failed to load'
      buildTime.value = 'Failed to load'
      buildHash.value = 'Failed to load'
    })
}

const loadData = async () => {
  const res = await getDashboardApi()
  if (!res) return
  server.value = res.data.server
  mysql.value = res.data.mysql
  redis.value = res.data.redis
  clickhouse.value = res.data.clickhouse
  rawPm.value = res.data.process
  if (res.data.cluster) clusterData.value = res.data.cluster

  // 选中的 worker 已下线 → 回退集群
  if (activeWorkerTab.value !== 'cluster') {
    const stillOnline = onlineWorkers.value.some(w => w.id === activeWorkerTab.value)
    if (!stillOnline) {
      activeWorkerTab.value = 'cluster'
      storage.set(SysKeys.dashboardWorkerTab, 'cluster')
    }
  }

  renderCharts()
}

// ========== 生命周期 ==========

const handleResize = () => {
  cpuChartInstance?.resize()
  memChartInstance?.resize()
  heapChartInstance?.resize()
  elChartInstance?.resize()
}

watch(chartDarkMode, () => renderCharts())
watch(activeWorkerTab, () => {
  storage.set(SysKeys.dashboardWorkerTab, activeWorkerTab.value)
  nextTick(renderCharts)
})
watch(showNodeCard, (show) => {
  // v-if 切换会销毁/重建 DOM，旧 ECharts 实例失效，先 dispose 释放再置 null
  heapChartInstance?.dispose()
  elChartInstance?.dispose()
  heapChartInstance = null
  elChartInstance = null
  if (show) nextTick(renderCharts)
})

let refreshTimer = null
// [人工决策-2026-08-06 22:30:09] 3s → 5s：本接口单次聚合 10 个子系统（server/mysql/redis/clickhouse/process/cluster），
// 多后端共库时每端各刷一份，负载按后端数放大。5s 对运维看板的观感差异可忽略，省掉 40% 轮询量。
const REFRESH_INTERVAL_MS = 5000
const startRefresh = () => { if (!refreshTimer) refreshTimer = setInterval(() => loadData().catch((e) => console.error(e)), REFRESH_INTERVAL_MS) }
const stopRefresh = () => { if (refreshTimer) { clearInterval(refreshTimer); refreshTimer = null } }

onMounted(() => {
  loadBuildInfo()
  window.addEventListener('resize', handleResize)
  // 无 monitor:dashboard:query 权限：不拉取也不轮询运维数据（后端同样已挂守卫，前端这里避免无谓 403 + 显示欢迎态）
  if (hasDashboardPerm) {
    loadData()
    startRefresh()
  }
})

onUnmounted(() => {
  window.removeEventListener('resize', handleResize)
  cpuChartInstance?.dispose()
  memChartInstance?.dispose()
  heapChartInstance?.dispose()
  elChartInstance?.dispose()
  stopRefresh()
})

onActivated(() => {
  handleResize()
  // 无 monitor:dashboard:query 权限：keep-alive 重新激活也不渲染图表/不轮询（与 onMounted 同门控，避免切回首页后持续 403）
  if (hasDashboardPerm) {
    renderCharts()
    startRefresh()
  }
})
onDeactivated(() => stopRefresh())
</script>

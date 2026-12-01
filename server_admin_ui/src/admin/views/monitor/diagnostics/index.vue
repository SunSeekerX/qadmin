<!-- src/views/monitor/diagnostics/index.vue 性能诊断（CPU 采样 / 实时指标 / AI 诊断 Key） -->
<template>
  <div class="app-container flex flex-col gap-3 min-h-0">
    <el-alert v-if="knownUnsupported" :title="backendHintText" type="warning" :closable="false" show-icon class="shrink-0" />

    <!-- 实时指标 -->
    <section class="shrink-0 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] overflow-hidden">
      <header class="flex flex-wrap items-center justify-between gap-2 px-3.5 py-2 border-0 border-b border-solid border-[var(--el-border-color-extra-light)] bg-[var(--el-fill-color-lighter)]">
        <div class="flex flex-wrap items-center gap-2 min-w-0">
          <h4 class="m-0 font-semibold text-[var(--el-text-color-primary)]">实时指标</h4>
          <template v-if="realtime">
            <CopyText :value="`${realtime.workerId} (pid ${realtime.pid})`" class="font-mono text-[var(--el-text-color-secondary)]" />
            <span class="text-[var(--el-text-color-secondary)] tabular-nums">· 运行 {{ fmtUptime(realtime.uptimeSec) }}</span>
          </template>
        </div>
        <div class="flex flex-wrap items-center gap-2 [&_.el-button+_.el-button]:!ml-0">
          <el-button icon="Refresh" :loading="realtimeLoading" :disabled="!supportsRealtime" @click="loadRealtime">刷新实时指标</el-button>
        </div>
      </header>
      <div class="p-3.5">
        <div v-if="realtime" class="grid grid-cols-2 md:grid-cols-4 gap-3">
          <div class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] px-3 py-2.5">
            <div class="text-[var(--el-text-color-secondary)] mb-1">进程 CPU</div>
            <div
              class="text-2xl font-bold tabular-nums"
              :class="realtime.cpuPercent > 80 ? 'text-[var(--el-color-danger)]' : realtime.cpuPercent > 50 ? 'text-[var(--el-color-warning)]' : 'text-[var(--el-text-color-primary)]'"
            >
              {{ realtime.cpuPercent }}%
            </div>
          </div>
          <div v-if="secondaryMetric" class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] px-3 py-2.5">
            <div class="text-[var(--el-text-color-secondary)] mb-1">{{ secondaryMetric.label }}</div>
            <div class="text-2xl font-bold tabular-nums" :class="secondaryMetricClass">{{ secondaryMetric.text }}</div>
          </div>
          <div class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] px-3 py-2.5">
            <div class="text-[var(--el-text-color-secondary)] mb-1">RSS</div>
            <div class="text-2xl font-bold tabular-nums text-[var(--el-text-color-primary)]">{{ fmtMb(realtime.memory.rss) }}</div>
          </div>
          <div class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] px-3 py-2.5">
            <div class="text-[var(--el-text-color-secondary)] mb-1">Heap 已用 / 总计</div>
            <div class="text-2xl font-bold tabular-nums text-[var(--el-text-color-primary)]">{{ fmtMb(realtime.memory.heapUsed) }} / {{ fmtMb(realtime.memory.heapTotal) }}</div>
          </div>
        </div>
        <div v-else-if="!realtimeLoading" class="py-5 text-center text-sm text-[var(--el-text-color-secondary)] select-none">点击刷新获取实时指标</div>
      </div>
    </section>

    <!-- CPU 采样 -->
    <AdminFilterBar @submit="runProfile(false)">
      <template #quick>
        <span class="font-semibold text-[var(--el-text-color-primary)]">CPU 采样（函数级热点）</span>
        <AdminStatusDot v-if="profileLoading" type="warning" pulse :label="`采样中，约 ${profileSeconds} 秒`" />
      </template>

      <el-select v-model="profileWorker" filterable clearable placeholder="目标 Worker" data-filter-ignore class="!field-w-44" @focus="loadWorkers">
        <el-option label="当前进程" value="" />
        <el-option label="全部 Worker" value="all" />
        <el-option v-for="worker in workerList" :key="worker.id" :label="`${worker.id} (${worker.lang})`" :value="worker.id" />
      </el-select>
      <el-select v-model="profileSeconds" data-filter-ignore class="!field-w-28">
        <el-option v-for="seconds in [5, 10, 30, 60]" :key="seconds" :label="`${seconds} 秒`" :value="seconds" />
      </el-select>

      <template #actions>
        <el-button type="primary" native-type="submit" :loading="profileLoading" :disabled="!supportsCpuProfile">开始采样</el-button>
        <el-button :loading="profileLoading" :disabled="!supportsCpuProfile" @click="runProfile(true)">采样并下载原始文件</el-button>
      </template>
    </AdminFilterBar>

    <section class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] p-3.5">
      <template v-if="profileResults.length">
        <div v-for="(result, index) in profileResults" :key="index" :class="index > 0 ? 'mt-4 pt-4 border-0 border-t border-solid border-[var(--el-border-color-lighter)]' : ''">
          <div class="mb-2 flex flex-wrap items-center gap-2 text-[var(--el-text-color-secondary)]">
            <template v-if="result.error">
              <AdminStatusDot type="danger" :label="`${result.workerId || 'unknown'}: ${result.error}`" />
            </template>
            <template v-else>
              <CopyText :value="result.workerId" class="font-mono font-medium text-[var(--el-text-color-primary)]" />
              <span class="tabular-nums">· 样本 {{ result.totalSamples }}</span>
              <span class="tabular-nums">· GC {{ result.special?.gcPct ?? '—' }}%</span>
              <span v-if="result.special?.idlePct != null" class="tabular-nums">· 空闲 {{ result.special.idlePct }}%</span>
              <span v-if="result.cpuMs != null" class="tabular-nums">· 累计 CPU {{ result.cpuMs.toFixed(1) }}ms</span>
            </template>
          </div>
          <VirtualTable v-if="result.hot" :data="result.hot" border max-height="min(480px, 50dvh)">
            <VirtualTableColumn label="自身占比" width="160" align="left">
              <template #default="{ row }">
                <el-progress :percentage="Math.min(100, row.pct)" :stroke-width="14" :format="() => row.pct + '%'" :status="row.pct > 30 ? 'exception' : row.pct > 10 ? 'warning' : ''" />
              </template>
            </VirtualTableColumn>
            <VirtualTableColumn semantic="duration" label="耗时(ms)" width="110" align="right" prop="ms" sortable />
            <VirtualTableColumn label="函数" min-width="220" prop="fn">
              <template #default="{ row }"><CopyText :value="row.fn" class="font-mono" nowrap /></template>
            </VirtualTableColumn>
            <VirtualTableColumn label="位置" min-width="280" prop="loc">
              <template #default="{ row }"><CopyText :value="row.loc" class="font-mono" nowrap /></template>
            </VirtualTableColumn>
          </VirtualTable>
        </div>
      </template>
      <div v-else-if="!profileLoading" class="py-5 text-center text-sm text-[var(--el-text-color-secondary)] select-none">选择目标 Worker 后开始采样</div>
    </section>

    <!-- AI 诊断 Key（仅超管可见） -->
    <section v-if="isAdmin && supportsDiagKey" class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] overflow-hidden">
      <header class="flex flex-wrap items-center justify-between gap-2 px-3.5 py-2 border-0 border-b border-solid border-[var(--el-border-color-extra-light)] bg-[var(--el-fill-color-lighter)]">
        <div class="flex items-center gap-2">
          <h4 class="m-0 font-semibold text-[var(--el-text-color-primary)]">AI 诊断接入</h4>
          <AdminStatusDot :type="diagKey ? 'success' : 'info'" :label="diagKey ? '已配置 Key' : '未配置'" />
        </div>
        <div class="flex flex-wrap items-center gap-2 [&_.el-button+_.el-button]:!ml-0">
          <el-button :disabled="!supportsDiagKey" @click="loadKey">读取 Key</el-button>
          <el-button v-if="!diagKey" type="primary" :loading="keyLoading" :disabled="!supportsDiagKey" @click="regenerateKey">生成 Key</el-button>
          <el-popconfirm v-else title="重置后旧 Key 立即失效，确定？" width="260" :disabled="!supportsDiagKey" @confirm="regenerateKey">
            <template #reference>
              <el-button type="danger" plain :loading="keyLoading" :disabled="!supportsDiagKey">重置 Key</el-button>
            </template>
          </el-popconfirm>
        </div>
      </header>
      <div class="p-3.5 flex flex-col gap-3">
        <el-alert type="warning" :closable="false" show-icon>
          免登录公开通道：持 Key 者可拉取生产内部状态并触发 CPU 采样。默认关闭，需后端设 MON_DIAG_PUBLIC_ENABLED=true 才生效；Key 走请求头 X-Diag-Key（勿放进 URL），泄露后立即重置。
        </el-alert>
        <template v-if="diagKey">
          <div class="flex flex-wrap items-center gap-2">
            <span class="text-[var(--el-text-color-secondary)]">诊断 Key：</span>
            <CopyText :value="keyVisible ? diagKey : diagKey.slice(0, 10) + '****'" :copy-value="diagKey" class="font-mono" />
            <el-button plain @click="keyVisible = !keyVisible">{{ keyVisible ? '隐藏' : '显示' }}</el-button>
          </div>
          <AdminCodeViewer v-if="supportsDiagPrompt" title="AI 诊断接入提示词" :value="aiPrompt" max-height="260px" />
        </template>
        <div v-else class="py-5 text-center text-sm text-[var(--el-text-color-secondary)] select-none">未配置 Key，AI 诊断接口处于关闭状态</div>
      </div>
    </section>
  </div>
</template>

<script setup>
import { computed, onMounted, ref } from 'vue'
import { ElMessage } from 'element-plus'

import AdminCodeViewer from '@/admin/components/admin_code_viewer.vue'
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as httpApis from '@/admin/libs/http_api.js'
import { hasRole } from '@/admin/libs/permission.js'
import { backendId, customUrl, getBaseApi } from '@/shared/libs/backend_config.js'
import { createProfileDownload } from './profile_download.js'

// 支持矩阵：8 个内置后端均已实现 diag 路由（index/realtime/report/workers/diag-key）。
const ALL_BUILTIN = ['nest', 'go', 'rust', 'php', 'py', 'java', 'kotlin', 'cs']
const FULL_CPU_PROFILE = ['go', 'nest', 'py', 'java', 'kotlin', 'cs']
const supportsRealtime = computed(() => !!customUrl.value || ALL_BUILTIN.includes(backendId.value))
const supportsCpuProfile = computed(() => !!customUrl.value || ALL_BUILTIN.includes(backendId.value))
const supportsDiagKey = computed(() => !!customUrl.value || ALL_BUILTIN.includes(backendId.value))
const supportsDiagPrompt = computed(() => !!customUrl.value || ALL_BUILTIN.includes(backendId.value))
const knownUnsupported = computed(() => !customUrl.value && !ALL_BUILTIN.includes(backendId.value))
const isCustomBackend = computed(() => !!customUrl.value)
const backendHintText = '此功能仅内置后端提供，当前后端无此接口，操作已禁用。'
const isAdmin = computed(() => hasRole('admin'))

const secondaryMetric = computed(() => {
  const stats = realtime.value
  if (!stats) return null
  if (Number.isFinite(stats.eventLoopUtilization)) {
    const val = stats.eventLoopUtilization
    return { label: '事件循环利用率 ELU', value: val, text: String(val), danger: val > 0.9, warn: val > 0.7 }
  }
  if (Number.isFinite(stats.processCpuLoad)) {
    const val = stats.processCpuLoad
    return { label: '系统 CPU 负载', value: val, text: String(val), danger: val > 0.9, warn: val > 0.7 }
  }
  if (Number.isFinite(stats.eventLoopLagMs)) {
    const val = stats.eventLoopLagMs
    return { label: '事件循环延迟', value: val, text: `${val} ms`, danger: val > 200, warn: val > 50 }
  }
  return { label: '事件循环利用率 ELU', value: null, text: '不适用', danger: false, warn: false }
})

const secondaryMetricClass = computed(() => {
  const metric = secondaryMetric.value
  if (!metric || metric.value === null) return 'text-[var(--el-text-color-placeholder)]'
  if (metric.danger) return 'text-[var(--el-color-danger)]'
  if (metric.warn) return 'text-[var(--el-color-warning)]'
  return 'text-[var(--el-text-color-primary)]'
})

// ========== 实时指标 ==========
const realtime = ref(null)
const realtimeLoading = ref(false)

const loadRealtime = async () => {
  realtimeLoading.value = true
  const res = await httpApis.getMonRealtimeStatsApi()
  realtimeLoading.value = false
  if (!res) return
  realtime.value = res.data
}

// ========== CPU 采样 ==========
const profileSeconds = ref(10)
const profileWorker = ref('')
const profileResults = ref([])
const profileLoading = ref(false)
const workerList = ref([])

const loadWorkers = async () => {
  const res = await httpApis.getMonDiagWorkersApi()
  if (res) workerList.value = res.data || []
}

const runProfile = async (withRaw) => {
  profileLoading.value = true
  const params = {
    seconds: profileSeconds.value,
    top: 50,
    ...(withRaw ? { format: 'raw' } : {}),
    ...(profileWorker.value ? { worker: profileWorker.value } : {}),
  }
  const res = await httpApis.runMonCpuProfileApi(params)
  profileLoading.value = false
  if (!res) return
  const data = res.data
  profileResults.value = Array.isArray(data.results) ? data.results : [data]
  if (withRaw) {
    for (const item of profileResults.value) {
      if (!item.raw) continue
      const { blob, extension } = createProfileDownload(item)
      const link = document.createElement('a')
      link.href = URL.createObjectURL(blob)
      link.download = `${item.workerId}_${Date.now()}.${extension}`
      link.click()
      URL.revokeObjectURL(link.href)
    }
  }
}

// ========== AI 诊断 Key ==========
const diagKey = ref(null)
const keyVisible = ref(false)
const keyLoading = ref(false)

const aiPrompt = computed(() => {
  const entryUrl = new URL(`${getBaseApi()}/monitor/diag/index`, window.location.origin).href
  const cpuHint = FULL_CPU_PROFILE.includes(backendId.value)
    ? '如 report 仍不足以定位，再继续调用 cpu-profile?seconds=10 做函数级热点采样。'
    : '当前后端 cpu-profile 为占位/降级（无函数级热点），只需使用 report 和 realtime 诊断。'
  return `帮我分析这个服务的性能问题。性能诊断接口（GET，鉴权走请求头 X-Diag-Key，不要把 Key 放进 URL）：\n入口：${entryUrl} ，请求时带请求头 X-Diag-Key: ${diagKey.value}\n先调 index 查看可用端点，再按需调用：report（综合报告）、realtime（实时 CPU/内存）。${cpuHint} 多 worker 部署，响应中 workerId 标识进程，可重复请求覆盖全部 worker。\n注：此通道默认关闭，需后端设 MON_DIAG_PUBLIC_ENABLED=true 才可用。`
})

const loadKey = async () => {
  const res = await httpApis.getMonDiagKeyApi()
  if (!res) return
  diagKey.value = res.data.key
}

const regenerateKey = async () => {
  keyLoading.value = true
  const res = await httpApis.regenerateMonDiagKeyApi()
  keyLoading.value = false
  if (!res) return
  diagKey.value = res.data.key
  keyVisible.value = true
  ElMessage.success('Key 已生成')
}

// ========== 工具 ==========
const fmtMb = (bytes) => (bytes / 1024 / 1024).toFixed(0) + ' MB'
const fmtUptime = (sec) => {
  const days = Math.floor(sec / 86400)
  const hours = Math.floor((sec % 86400) / 3600)
  const minutes = Math.floor((sec % 3600) / 60)
  return days > 0 ? `${days}d ${hours}h ${minutes}m` : `${hours}h ${minutes}m`
}

onMounted(() => {
  if (!supportsRealtime.value || isCustomBackend.value) return
  void loadRealtime()
  if (isAdmin.value && supportsDiagKey.value) void loadKey()
})
</script>

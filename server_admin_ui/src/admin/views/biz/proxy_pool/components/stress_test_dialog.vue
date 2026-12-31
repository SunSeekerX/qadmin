<template>
  <el-dialog v-model="visible" :title="`压测 - ${proxyName}`" width="min(960px, 95vw)" destroy-on-close :close-on-click-modal="false" @close="handleClose">
    <!-- 活跃任务 -->
    <div v-if="phase === 'config' && activeTasks.length" class="mb-4">
      <div class="text-sm font-medium mb-2">运行中任务 ({{ activeTasks.length }})</div>
      <div v-for="task in activeTasks" :key="task.taskId" class="flex items-center justify-between px-3 py-2 bg-gray-50 dark:bg-gray-800 rounded mb-1">
        <div class="text-sm">
          <el-tag :type="task.status === 'running' ? 'warning' : 'info'">{{ task.status }}</el-tag>
          <span class="ml-2">{{ getProxyName(task.proxyId) }}</span>
          <span class="text-t-muted ml-2">{{ modeLabels[task.mode] || task.mode }}</span>
          <span class="text-t-muted ml-2">{{ formatTaskTime(task.createdAt) }}</span>
        </div>
        <el-button v-if="task.status === 'running'" type="danger" plain @click="handleStopTask(task.taskId)">停止</el-button>
      </div>
    </div>

    <!-- 配置表单 -->
    <div v-if="phase === 'config'">
      <el-form v-config-diff="formDiff" :model="form" label-width="auto">
        <div class="grid grid-cols-1 md:grid-cols-2 gap-x-4">
          <el-form-item label="测试模式" data-config-key="mode">
            <el-select v-model="form.mode" style="width: 100%">
              <el-option label="定量模式" value="count" />
              <el-option label="定时模式" value="duration" />
              <el-option label="阶梯模式" value="step" />
              <el-option label="探索上限" value="explore" />
              <el-option label="带宽测试" value="bandwidth" />
              <el-option label="SOCKS 诊断" value="socks_diag" />
            </el-select>
          </el-form-item>
          <el-form-item label="目标" data-config-key="targetUrl">
            <el-select v-model="form.targetUrl" filterable allow-create default-first-option placeholder="默认 Google，可输入自定义 URL" style="width: 100%">
              <el-option v-for="t in presetTargets" :key="t.id" :label="t.label" :value="t.url" />
            </el-select>
          </el-form-item>
          <el-form-item v-if="!['bandwidth','socks_diag'].includes(form.mode)" label="并发数" data-config-key="concurrency">
            <el-input-number v-model="form.concurrency" :min="1" />
          </el-form-item>
          <el-form-item v-if="form.mode === 'count'" label="请求总数" data-config-key="totalCount">
            <el-input-number v-model="form.totalCount" :min="1" :step="100" />
          </el-form-item>
          <el-form-item v-if="form.mode === 'duration'" label="持续秒数" data-config-key="durationSec">
            <el-input-number v-model="form.durationSec" :min="1" />
          </el-form-item>
          <el-form-item v-if="form.mode === 'step'" label="阶梯并发" data-config-key="stepsText">
            <el-input v-model="form.stepsText" placeholder="10,50,100,200" />
          </el-form-item>
          <el-form-item v-if="['step','explore'].includes(form.mode)" label="每级秒数" data-config-key="stepSeconds">
            <el-input-number v-model="form.stepSeconds" :min="1" />
          </el-form-item>
          <el-form-item v-if="form.mode === 'explore'" label="错误率阈值%" data-config-key="errorThreshold">
            <el-input-number v-model="form.errorThreshold" :min="1" />
          </el-form-item>
          <el-form-item v-if="form.mode === 'explore'" label="P95阈值ms" data-config-key="latencyThreshold">
            <el-input-number v-model="form.latencyThreshold" :min="100" :step="500" />
          </el-form-item>
          <el-form-item v-if="form.mode === 'explore'" label="总时长(秒)" data-config-key="exploreDurationSec">
            <el-input-number v-model="form.exploreDurationSec" :min="10" />
            <div class="text-sm text-t-muted mt-1">探索模式总运行时长上限</div>
          </el-form-item>
          <el-form-item v-if="form.mode === 'bandwidth'" label="测试次数" data-config-key="bandwidthSamples">
            <el-input-number v-model="form.bandwidthSamples" :min="1" />
          </el-form-item>
          <el-form-item v-if="form.mode === 'bandwidth'" label="下载 URL" data-config-key="bandwidthUrl">
            <el-input v-model="form.bandwidthUrl" placeholder="默认 Cloudflare 10MB" />
          </el-form-item>
          <el-form-item v-if="form.mode === 'socks_diag'" label="采样次数" data-config-key="socksSamples">
            <el-input-number v-model="form.socksSamples" :min="1" />
          </el-form-item>
          <el-form-item v-if="form.mode === 'socks_diag'" label="长连接秒数" data-config-key="keepAliveSec">
            <el-input-number v-model="form.keepAliveSec" :min="1" />
          </el-form-item>
          <el-form-item label="超时(秒)" data-config-key="timeoutSec">
            <el-input-number v-model="form.timeoutSec" :min="1" />
          </el-form-item>
          <el-form-item v-if="!['bandwidth','socks_diag'].includes(form.mode)" label="请求方法" data-config-key="method">
            <el-select v-model="form.method" style="width: 100%">
              <el-option label="HEAD" value="HEAD" />
              <el-option label="GET" value="GET" />
            </el-select>
          </el-form-item>
        </div>
      </el-form>
    </div>

    <!-- 运行中 -->
    <div v-if="phase === 'running'" class="space-y-4">
      <div class="flex items-center justify-between">
        <div class="flex items-center gap-2">
          <el-icon class="is-loading"><Refresh /></el-icon>
          <span class="text-sm font-medium">{{ progressPhase || '压测进行中...' }}</span>
        </div>
        <el-button type="danger" plain @click="handleStop">停止</el-button>
      </div>
      <!-- 进度条 -->
      <div>
        <div class="flex justify-between text-sm text-t-muted mb-1">
          <span>{{ liveStats.completed }}{{ liveStats.total ? ` / ${liveStats.total}` : '' }} 请求</span>
          <span>{{ (liveStats.elapsedMs / 1000).toFixed(1) }}s</span>
        </div>
        <el-progress :percentage="progressPercent" :stroke-width="8" :show-text="false" :color="liveStats.errorRate > 10 ? '#f56c6c' : liveStats.errorRate > 3 ? '#e6a23c' : '#67c23a'" />
      </div>
      <!-- 实时指标 -->
      <div class="grid grid-cols-2 sm:grid-cols-4 gap-3">
        <div class="bg-t-surface-alt rounded-lg p-3 text-center">
          <div class="text-sm text-t-secondary">已完成</div>
          <div class="text-lg font-bold">{{ liveStats.completed }}</div>
        </div>
        <div class="bg-t-surface-alt rounded-lg p-3 text-center">
          <div class="text-sm text-t-secondary">错误率</div>
          <div class="text-lg font-bold" :class="liveStats.errorRate > 10 ? 'text-red-500' : 'text-green-500'">{{ liveStats.errorRate }}%</div>
        </div>
        <div class="bg-t-surface-alt rounded-lg p-3 text-center">
          <div class="text-sm text-t-secondary">RPS</div>
          <div class="text-lg font-bold text-blue-500">{{ liveStats.rps }}</div>
        </div>
        <div class="bg-t-surface-alt rounded-lg p-3 text-center">
          <div class="text-sm text-t-secondary">并发</div>
          <div class="text-lg font-bold">{{ liveStats.concurrency }}</div>
        </div>
      </div>
      <!-- 实时图表 -->
      <div class="bg-t-surface border rounded-lg p-4">
        <div ref="liveChartRef" class="h-48" />
      </div>
    </div>

    <!-- 结果 -->
    <div v-if="phase === 'done'" class="space-y-4">
      <div class="flex items-center gap-2">
        <el-button @click="phase = 'config'">重新配置</el-button>
        <el-tag v-if="result._stopped" type="warning">手动停止（数据不完整）</el-tag>
      </div>
      <!-- 概览 -->
      <div class="grid grid-cols-2 sm:grid-cols-5 gap-3">
        <div class="bg-t-surface-alt rounded-lg p-3 text-center">
          <div class="text-sm text-t-secondary">总请求</div>
          <div class="text-xl font-bold">{{ result.totalRequests }}</div>
        </div>
        <div class="bg-t-surface-alt rounded-lg p-3 text-center">
          <div class="text-sm text-t-secondary">错误率</div>
          <div class="text-xl font-bold" :class="result.errorRate > 10 ? 'text-red-500' : result.errorRate > 3 ? 'text-yellow-500' : 'text-green-500'">{{ result.errorRate }}%</div>
        </div>
        <div class="bg-t-surface-alt rounded-lg p-3 text-center">
          <div class="text-sm text-t-secondary">RPS</div>
          <div class="text-xl font-bold text-blue-500">{{ result.rps }}</div>
        </div>
        <div class="bg-t-surface-alt rounded-lg p-3 text-center">
          <div class="text-sm text-t-secondary">耗时</div>
          <div class="text-xl font-bold">{{ (result.durationMs / 1000).toFixed(1) }}s</div>
        </div>
        <div v-if="result.maxConcurrency" class="bg-t-surface-alt rounded-lg p-3 text-center">
          <div class="text-sm text-t-secondary">最大并发</div>
          <div class="text-xl font-bold text-green-500">{{ result.maxConcurrency }}</div>
        </div>
      </div>
      <!-- 延迟分布 -->
      <div v-if="result.latencyAvg" class="bg-t-surface border rounded-lg p-4">
        <div class="font-medium mb-2 text-sm">延迟分布 (ms)</div>
        <div class="grid grid-cols-3 sm:grid-cols-7 gap-2 text-center text-sm">
          <div><div class="text-t-secondary">Min</div><div class="font-mono">{{ result.latencyMin }}</div></div>
          <div><div class="text-t-secondary">Avg</div><div class="font-mono">{{ result.latencyAvg }}</div></div>
          <div><div class="text-t-secondary">P50</div><div class="font-mono">{{ result.latencyP50 }}</div></div>
          <div><div class="text-t-secondary">P95</div><div class="font-mono">{{ result.latencyP95 }}</div></div>
          <div><div class="text-t-secondary">P99</div><div class="font-mono">{{ result.latencyP99 }}</div></div>
          <div><div class="text-t-secondary">Max</div><div class="font-mono">{{ result.latencyMax }}</div></div>
          <div><div class="text-t-secondary">Jitter</div><div class="font-mono">{{ result.latencyStdDev }}</div></div>
        </div>
      </div>
      <!-- 带宽 -->
      <div v-if="result.bandwidth" class="bg-t-surface border rounded-lg p-4">
        <div class="font-medium mb-2 text-sm">带宽测试</div>
        <div class="grid grid-cols-2 sm:grid-cols-4 gap-2 text-center text-sm">
          <div><div class="text-t-secondary">平均速度</div><div class="font-mono text-lg font-bold text-blue-500">{{ result.bandwidth.speedAvgMbps }} Mbps</div></div>
          <div><div class="text-t-secondary">最小</div><div class="font-mono">{{ result.bandwidth.speedMinMbps }} Mbps</div></div>
          <div><div class="text-t-secondary">最大</div><div class="font-mono">{{ result.bandwidth.speedMaxMbps }} Mbps</div></div>
          <div><div class="text-t-secondary">抖动</div><div class="font-mono">{{ result.bandwidth.speedStdDevMbps }} Mbps</div></div>
        </div>
        <div class="text-sm text-t-muted mt-2">下载 {{ formatBytes(result.bandwidth.downloadBytes) }}，{{ result.bandwidth.samples }} 次采样</div>
      </div>
      <!-- SOCKS 诊断 -->
      <div v-if="result.socksDiag" class="space-y-3">
        <div v-if="result.socksDiag.handshakeBreakdown?.samples" class="bg-t-surface border rounded-lg p-4">
          <div class="font-medium mb-2 text-sm">握手延迟拆分 ({{ result.socksDiag.handshakeBreakdown.samples }} 次采样平均)</div>
          <div class="grid grid-cols-5 gap-2 text-center text-sm">
            <div><div class="text-t-secondary">TCP</div><div class="font-mono">{{ result.socksDiag.handshakeBreakdown.tcpConnectMs }}ms</div></div>
            <div><div class="text-t-secondary">SOCKS</div><div class="font-mono">{{ result.socksDiag.handshakeBreakdown.socksHandshakeMs }}ms</div></div>
            <div><div class="text-t-secondary">TLS</div><div class="font-mono">{{ result.socksDiag.handshakeBreakdown.tlsHandshakeMs }}ms</div></div>
            <div><div class="text-t-secondary">首字节</div><div class="font-mono">{{ result.socksDiag.handshakeBreakdown.firstByteMs }}ms</div></div>
            <div><div class="text-t-secondary">总计</div><div class="font-mono font-bold">{{ result.socksDiag.handshakeBreakdown.totalMs }}ms</div></div>
          </div>
        </div>
        <div v-if="result.socksDiag.ipRotation" class="bg-t-surface border rounded-lg p-4">
          <div class="font-medium mb-2 text-sm">IP 轮转 ({{ result.socksDiag.ipRotation.samples }} 次请求)</div>
          <div class="text-sm">出口 IP 数量: <span class="font-bold">{{ result.socksDiag.ipRotation.ipCount }}</span></div>
          <div class="flex flex-wrap gap-2 mt-2">
            <el-tag v-for="(count, ip) in result.socksDiag.ipRotation.ipDist" :key="ip">{{ ip }} ({{ count }}次)</el-tag>
          </div>
        </div>
        <div v-if="result.socksDiag.dnsLeak" class="bg-t-surface border rounded-lg p-4">
          <div class="font-medium mb-2 text-sm">DNS 泄漏检测</div>
          <el-tag :type="result.socksDiag.dnsLeak.leakDetected ? 'danger' : 'success'">
            {{ result.socksDiag.dnsLeak.leakDetected ? '检测到泄漏' : '无泄漏' }}
          </el-tag>
          <div class="text-sm text-t-muted mt-1">{{ result.socksDiag.dnsLeak.explanation }}</div>
        </div>
        <div v-if="result.socksDiag.keepAlive" class="bg-t-surface border rounded-lg p-4">
          <div class="font-medium mb-2 text-sm">长连接稳定性 ({{ result.socksDiag.keepAlive.durationSec }}s)</div>
          <el-tag :type="result.socksDiag.keepAlive.disconnected ? 'danger' : 'success'">
            {{ result.socksDiag.keepAlive.disconnected ? `断开于 ${result.socksDiag.keepAlive.disconnectAtMs}ms` : '连接稳定' }}
          </el-tag>
          <span class="text-sm text-t-muted ml-2">发送 {{ result.socksDiag.keepAlive.requestsSent }} 次，成功 {{ result.socksDiag.keepAlive.requestsOk }} 次</span>
          <div v-if="result.socksDiag.keepAlive.error" class="text-sm text-red-400 mt-1">{{ result.socksDiag.keepAlive.error }}</div>
        </div>
        <div v-if="result.socksDiag.reuseTest" class="bg-t-surface border rounded-lg p-4">
          <div class="font-medium mb-2 text-sm">连接复用</div>
          <div class="grid grid-cols-3 gap-2 text-center text-sm">
            <div><div class="text-t-secondary">新建连接</div><div class="font-mono">{{ result.socksDiag.reuseTest.newConnAvgMs }}ms</div></div>
            <div><div class="text-t-secondary">复用连接</div><div class="font-mono">{{ result.socksDiag.reuseTest.reuseAvgMs }}ms</div></div>
            <div><div class="text-t-secondary">提速</div><div class="font-mono font-bold text-green-500">{{ result.socksDiag.reuseTest.speedupPercent }}%</div></div>
          </div>
        </div>
      </div>
      <!-- 错误分类 -->
      <div v-if="Object.keys(result.errorBreakdown || {}).length" class="bg-t-surface border rounded-lg p-4">
        <div class="font-medium mb-2 text-sm">错误分类</div>
        <div class="flex flex-wrap gap-2">
          <el-tag v-for="(count, errType) in result.errorBreakdown" :key="errType" type="danger">{{ errorTypeLabels[errType] || errType }}: {{ count }}</el-tag>
        </div>
      </div>
      <!-- 阶梯/探索结果表 -->
      <div v-if="result.steps?.length" class="bg-t-surface border rounded-lg p-4">
        <div class="font-medium mb-2 text-sm">各级结果</div>
        <VirtualTable :data="result.steps" border max-height="min(400px, 50dvh)">
          <VirtualTableColumn prop="concurrency" label="并发" width="70" />
          <VirtualTableColumn label="请求" width="70"><template #default="{ row }">{{ row.totalRequests }}</template></VirtualTableColumn>
          <VirtualTableColumn label="错误率" width="75"><template #default="{ row }"><span :class="row.errorRate > 10 ? 'text-red-500' : ''">{{ row.errorRate }}%</span></template></VirtualTableColumn>
          <VirtualTableColumn label="RPS" width="70"><template #default="{ row }">{{ row.rps }}</template></VirtualTableColumn>
          <VirtualTableColumn label="Avg" width="65"><template #default="{ row }">{{ row.latencyAvg }}ms</template></VirtualTableColumn>
          <VirtualTableColumn label="P95" width="65"><template #default="{ row }">{{ row.latencyP95 }}ms</template></VirtualTableColumn>
          <VirtualTableColumn label="P99" width="65"><template #default="{ row }">{{ row.latencyP99 }}ms</template></VirtualTableColumn>
          <VirtualTableColumn label="Jitter" width="65"><template #default="{ row }">{{ row.latencyStdDev }}</template></VirtualTableColumn>
          <VirtualTableColumn label="错误"><template #default="{ row }">
            <span v-for="(count, errType) in (row.errorBreakdown || {})" :key="errType" class="text-sm text-red-400 mr-2">{{ errorTypeLabels[errType] || errType }}:{{ count }}</span>
            <span v-if="!Object.keys(row.errorBreakdown || {}).length" class="text-t-muted">-</span>
          </template></VirtualTableColumn>
        </VirtualTable>
      </div>
      <!-- 最终图表 -->
      <div v-if="chartData.length > 1" class="bg-t-surface border rounded-lg p-4">
        <div class="font-medium mb-2 text-sm">实时趋势</div>
        <div ref="finalChartRef" class="h-48" />
      </div>
    </div>

    <template #footer>
      <el-button v-if="phase === 'config'" text type="info" @click="form = getDefaultForm(); ElMessage.success('已重置为默认')" class="!float-left">重置为默认</el-button>
      <el-button @click="visible = false">关闭</el-button>
      <el-button v-if="phase === 'config'" type="primary" @click="handleStart" :loading="starting">开始压测</el-button>
    </template>
  </el-dialog>
</template>

<script setup>
import { ref, computed, nextTick, watch, onBeforeUnmount } from 'vue'
import { Refresh } from '@element-plus/icons-vue'
import { ElMessage } from 'element-plus'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { echarts, getChartColors } from '@/shared/libs/echarts.js'
import { createRealtimeUpdater } from '@/shared/libs/realtime_flash.js'
import { formatUtc } from '@/shared/libs/lib.js'
import { getBaseApi } from '@/shared/libs/backend_config.js'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import * as httpApis from '../http_api.js'
import { useProxyPoolStore } from '../store.js'

const props = defineProps({ proxyId: Number, proxyName: String, modelValue: Boolean })
const emit = defineEmits(['update:modelValue'])

const store = useProxyPoolStore()

const visible = ref(false)
watch(() => props.modelValue, (v) => { visible.value = v })
watch(visible, (v) => emit('update:modelValue', v))

const modeLabels = { count: '定量', duration: '定时', step: '阶梯', explore: '探索', bandwidth: '带宽', socks_diag: 'SOCKS诊断' }
const activeTasks = ref([])

const getProxyName = (proxyId) => {
  const proxy = store.proxies.find(p => p.id === proxyId)
  return proxy ? proxy.name : `#${proxyId}`
}

const formatTaskTime = (ts) => formatUtc(ts, 'HH:mm:ss')

const fetchActiveTasks = async () => {
  const res = await httpApis.stressTestTasksApi()
  activeTasks.value = res.data ?? []
}

const handleStopTask = async (tid) => {
  const res = await httpApis.stressTestStopApi(tid)
  if (res.code === 200) {
    ElMessage.success('已停止')
    await fetchActiveTasks()
  }
}

const phase = ref('config') // config / running / done
const starting = ref(false)
const taskId = ref('')
const currentTicket = ref('')
const result = ref(null)
const progressPhase = ref('')
let eventSource = null
let reconnectTimer = null
let sseGeneration = 0

const liveStats = ref({ completed: 0, errorRate: 0, rps: 0, concurrency: 0, elapsedMs: 0 })
const chartData = ref([])

const progressPercent = computed(() => {
  const { completed, total } = liveStats.value
  if (total > 0) return Math.min(100, Math.round(completed / total * 100))
  if (completed > 0) return Math.min(99, Math.round(completed / (completed + 10) * 100))
  return 0
})

const liveChartRef = ref(null)
const finalChartRef = ref(null)
let liveChart = null

const presetTargets = ref([
  { id: 'google', label: 'Google', url: 'https://www.google.com' },
  { id: 'cloudflare', label: 'Cloudflare', url: 'https://1.1.1.1/cdn-cgi/trace' },
  { id: 'openai', label: 'OpenAI API', url: 'https://api.openai.com/v1/models' },
  { id: 'anthropic', label: 'Anthropic API', url: 'https://api.anthropic.com/v1/messages' },
  { id: 'gemini', label: 'Gemini API', url: 'https://generativelanguage.googleapis.com/$discovery/rest' },
  { id: 'httpbin', label: 'HTTPBin', url: 'https://httpbin.org/get' },
])

const fetchTargets = async () => {
  const res = await httpApis.stressTestTargetsApi()
  if (res.data?.length) presetTargets.value = res.data
}

const errorTypeLabels = {
  timeout: '超时', conn_refused: '连接拒绝', socks_error: 'SOCKS 错误',
  tls_error: 'TLS 错误', dns_error: 'DNS 错误', conn_reset: '连接重置',
  fd_exhaustion: 'FD 耗尽', download_error: '下载错误', request_build: '请求构建失败', other: '其他',
}

const form = ref(getDefaultForm())

const formDiff = useConfigDiff(form, getDefaultForm, {
  enabled: () => visible.value && phase.value === 'config',
  skipWhen: (path, cur) => {
    const mode = cur?.mode
    if (['concurrency', 'method'].includes(path) && ['bandwidth', 'socks_diag'].includes(mode)) return true
    if (path === 'totalCount' && mode !== 'count') return true
    if (path === 'durationSec' && mode !== 'duration') return true
    if (path === 'stepsText' && mode !== 'step') return true
    if (path === 'stepSeconds' && !['step', 'explore'].includes(mode)) return true
    if (['errorThreshold', 'latencyThreshold', 'exploreDurationSec'].includes(path) && mode !== 'explore') return true
    if (['bandwidthSamples', 'bandwidthUrl'].includes(path) && mode !== 'bandwidth') return true
    if (['socksSamples', 'keepAliveSec'].includes(path) && mode !== 'socks_diag') return true
    return false
  },
})

function getDefaultForm() {
  return {
    mode: 'count', targetUrl: '', method: 'HEAD',
    concurrency: 50, totalCount: 200, durationSec: 15,
    stepsText: '10,50,100,200', stepSeconds: 10, timeoutSec: 15,
    errorThreshold: 15, latencyThreshold: 5000, exploreDurationSec: 120,
    bandwidthSamples: 3, bandwidthUrl: '',
    socksSamples: 5, keepAliveSec: 30,
  }
}

const formatBytes = (bytes) => {
  if (bytes < 1024) return bytes + ' B'
  if (bytes < 1024 * 1024) return (bytes / 1024).toFixed(1) + ' KB'
  return (bytes / 1024 / 1024).toFixed(1) + ' MB'
}

let closedDuringStart = false

const handleStart = async () => {
  starting.value = true
  closedDuringStart = false
  const payload = {
    proxyId: props.proxyId,
    mode: form.value.mode,
    targetUrl: form.value.targetUrl || undefined,
    method: form.value.method,
    concurrency: form.value.concurrency,
    totalCount: form.value.totalCount,
    durationSec: form.value.mode === 'explore' ? form.value.exploreDurationSec : form.value.durationSec,
    timeoutSec: form.value.timeoutSec,
    bandwidthSamples: form.value.bandwidthSamples,
    bandwidthUrl: form.value.bandwidthUrl || undefined,
    stepSeconds: form.value.stepSeconds,
    errorThreshold: form.value.errorThreshold,
    latencyThreshold: form.value.latencyThreshold,
    socksSamples: form.value.socksSamples,
    keepAliveSec: form.value.keepAliveSec,
  }
  if (form.value.mode === 'step') {
    payload.steps = form.value.stepsText.split(',').map(s => parseInt(s.trim())).filter(n => n > 0)
  }

  const res = await httpApis.stressTestStartApi(payload)
  console.log('[StressTest] startApi response:', JSON.stringify(res))
  starting.value = false
  if (!res.data?.taskId) {
    return
  }

  if (closedDuringStart) {
    httpApis.stressTestStopApi(res.data.taskId)
    return
  }

  taskId.value = res.data.taskId
  const ticket = res.data.ticket
  phase.value = 'running'
  chartData.value = []
  liveStats.value = { completed: 0, total: 0, errorRate: 0, rps: 0, concurrency: 0, elapsedMs: 0 }
  await nextTick()
  initLiveChart()
  connectSSE(res.data.taskId, ticket)
}

const handleStop = async () => {
  if (taskId.value) {
    await httpApis.stressTestStopApi(taskId.value)
  }
}

const handleClose = () => {
  if (starting.value) closedDuringStart = true
  if (phase.value === 'running' && taskId.value) {
    httpApis.stressTestStopApi(taskId.value)
  }
  disconnectSSE()
  if (phase.value === 'running') phase.value = 'config'
}

const connectSSE = (tid, ticket) => {
  disconnectSSE()
  currentTicket.value = ticket
  const gen = ++sseGeneration
  const updateProgress = createRealtimeUpdater()
  const url = `${getBaseApi()}/proxy/stress-test/stream/${tid}?ticket=${ticket}`
  eventSource = new EventSource(url)
  eventSource.onmessage = (event) => {
    if (gen !== sseGeneration) return
    try {
      const snap = JSON.parse(event.data)
      updateProgress(() => handleSnapshot(snap))
    } catch {}
  }
  eventSource.onerror = () => {
    if (gen !== sseGeneration) {
      // 旧连接报错，不动当前连接
      return
    }
    if (eventSource) { eventSource.close(); eventSource = null }
    if (phase.value === 'running') {
      reconnectTimer = setTimeout(() => {
        reconnectTimer = null
        if (gen !== sseGeneration) return
        if (phase.value === 'running' && taskId.value && currentTicket.value) {
          connectSSE(taskId.value, currentTicket.value)
        }
      }, 2000)
    }
  }
}

const disconnectSSE = () => {
  if (reconnectTimer) { clearTimeout(reconnectTimer); reconnectTimer = null }
  if (eventSource) { eventSource.close(); eventSource = null }
}

const handleSnapshot = (snap) => {
  if (snap.type === 'progress') {
    liveStats.value = {
      completed: snap.completed || 0,
      total: snap.total || 0,
      errorRate: snap.errorRate || 0,
      rps: snap.rps || 0,
      concurrency: snap.concurrency || 0,
      elapsedMs: snap.elapsedMs || 0,
    }
    if (snap.data?.phase) progressPhase.value = snap.data.phase
    chartData.value.push({
      time: (snap.elapsedMs / 1000).toFixed(1),
      rps: snap.rps || 0,
      errorRate: snap.errorRate || 0,
      latencyAvg: snap.latencyAvg || 0,
      latencyP95: snap.latencyP95 || 0,
    })
    updateLiveChart()
  } else if (snap.type === 'done' || snap.type === 'stopped') {
    result.value = snap.data
    result.value._stopped = snap.type === 'stopped'
    phase.value = 'done'
    disconnectSSE()
    nextTick(renderFinalChart)
  } else if (snap.type === 'error') {
    ElMessage.error(snap.data?.error ?? '压测出错')
    phase.value = 'config'
    disconnectSSE()
  }
}

const initLiveChart = () => {
  if (!liveChartRef.value) return
  liveChart = echarts.init(liveChartRef.value)
  updateLiveChart()
}

const updateLiveChart = () => {
  if (!liveChart) return
  const { textColor, gridColor, tooltipBg, tooltipText } = getChartColors()
  const data = chartData.value
  const times = data.map(d => d.time + 's')
  liveChart.setOption({
    tooltip: { trigger: 'axis', backgroundColor: tooltipBg, textStyle: { color: tooltipText, fontSize: 14 } },
    legend: { data: ['RPS', '错误率%', 'Avg(ms)', 'P95(ms)'], textStyle: { color: textColor, fontSize: 14 }, top: 0 },
    grid: { left: 45, right: 45, top: 30, bottom: 20 },
    xAxis: { type: 'category', data: times, axisLabel: { color: textColor, fontSize: 14 }, axisLine: { lineStyle: { color: gridColor } } },
    yAxis: [
      { type: 'value', name: 'ms/RPS', axisLabel: { color: textColor, fontSize: 14 }, splitLine: { lineStyle: { color: gridColor } } },
      { type: 'value', name: '%', max: 100, axisLabel: { color: textColor, fontSize: 14 }, splitLine: { show: false } },
    ],
    series: [
      { name: 'RPS', type: 'line', data: data.map(d => d.rps), smooth: true, lineStyle: { width: 2 } },
      { name: '错误率%', type: 'line', yAxisIndex: 1, data: data.map(d => d.errorRate), smooth: true, lineStyle: { width: 2, color: '#f56c6c' }, itemStyle: { color: '#f56c6c' } },
      { name: 'Avg(ms)', type: 'line', data: data.map(d => d.latencyAvg), smooth: true, lineStyle: { width: 1, type: 'dashed' } },
      { name: 'P95(ms)', type: 'line', data: data.map(d => d.latencyP95), smooth: true, lineStyle: { width: 1, type: 'dotted' } },
    ],
  }, true)
}

const renderFinalChart = () => {
  if (!finalChartRef.value || chartData.value.length < 2) return
  const chart = echarts.init(finalChartRef.value)
  const { textColor, gridColor, tooltipBg, tooltipText } = getChartColors()
  const data = chartData.value
  const times = data.map(d => d.time + 's')
  chart.setOption({
    tooltip: { trigger: 'axis', backgroundColor: tooltipBg, textStyle: { color: tooltipText, fontSize: 14 } },
    legend: { data: ['RPS', '错误率%', 'Avg(ms)', 'P95(ms)'], textStyle: { color: textColor, fontSize: 14 }, top: 0 },
    grid: { left: 45, right: 45, top: 30, bottom: 20 },
    xAxis: { type: 'category', data: times, axisLabel: { color: textColor, fontSize: 14 }, axisLine: { lineStyle: { color: gridColor } } },
    yAxis: [
      { type: 'value', name: 'ms/RPS', axisLabel: { color: textColor, fontSize: 14 }, splitLine: { lineStyle: { color: gridColor } } },
      { type: 'value', name: '%', max: 100, axisLabel: { color: textColor, fontSize: 14 }, splitLine: { show: false } },
    ],
    series: [
      { name: 'RPS', type: 'line', data: data.map(d => d.rps), smooth: true, lineStyle: { width: 2 } },
      { name: '错误率%', type: 'line', yAxisIndex: 1, data: data.map(d => d.errorRate), smooth: true, lineStyle: { width: 2, color: '#f56c6c' }, itemStyle: { color: '#f56c6c' } },
      { name: 'Avg(ms)', type: 'line', data: data.map(d => d.latencyAvg), smooth: true, lineStyle: { width: 1, type: 'dashed' } },
      { name: 'P95(ms)', type: 'line', data: data.map(d => d.latencyP95), smooth: true, lineStyle: { width: 1, type: 'dotted' } },
    ],
  })
}

watch(phase, (val) => {
  if (val !== 'running') {
    liveChart?.dispose()
    liveChart = null
  }
})

onBeforeUnmount(() => {
  disconnectSSE()
  liveChart?.dispose()
})

watch(visible, (v) => {
  if (v) {
    phase.value = 'config'
    result.value = null
    chartData.value = []
    form.value = getDefaultForm()
    fetchTargets()
    fetchActiveTasks()
  }
})
</script>

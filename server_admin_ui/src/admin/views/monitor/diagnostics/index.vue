<!-- src/views/monitor/diagnostics/index.vue 性能诊断（CPU 采样 / 实时指标 / AI 诊断 Key） -->
<template>
  <div class="app-container">
    <el-alert v-if="knownUnsupported || isCustomBackend || limitedSupport" type="info" :closable="false" show-icon class="mb-4">
      {{ backendHintText }}
    </el-alert>
    <!-- 实时指标 -->
    <el-card shadow="never" class="mb-4">
      <template #header>
        <div class="flex items-center gap-2">
          <span>实时指标（1 秒窗口实测）</span>
          <el-button @click="loadRealtime" :loading="realtimeLoading" :disabled="!supportsRealtime">刷新</el-button>
          <span v-if="realtime" class="text-sm text-gray-500">worker: {{ realtime.workerId }} (pid {{ realtime.pid }}) · 运行 {{ fmtUptime(realtime.uptimeSec) }}</span>
        </div>
      </template>
      <div v-if="realtime" class="flex flex-wrap gap-8">
        <div>
          <div class="text-sm text-gray-500 mb-1">进程 CPU（单核 100% 为满）</div>
          <div class="text-2xl font-bold" :class="realtime.cpuPercent > 80 ? 'text-red-500' : realtime.cpuPercent > 50 ? 'text-orange-500' : ''">{{ realtime.cpuPercent }}%</div>
        </div>
        <div v-if="secondaryMetric">
          <div class="text-sm text-gray-500 mb-1">{{ secondaryMetric.label }}</div>
          <div class="text-2xl font-bold" :class="secondaryMetricClass">{{ secondaryMetric.text }}</div>
        </div>
        <div>
          <div class="text-sm text-gray-500 mb-1">RSS</div>
          <div class="text-2xl font-bold">{{ fmtMb(realtime.memory.rss) }}</div>
        </div>
        <div>
          <div class="text-sm text-gray-500 mb-1">Heap 已用 / 总计</div>
          <div class="text-2xl font-bold">{{ fmtMb(realtime.memory.heapUsed) }} / {{ fmtMb(realtime.memory.heapTotal) }}</div>
        </div>
      </div>
      <el-empty v-else-if="!realtimeLoading" description="点击刷新获取（耗时约 1 秒）" :image-size="60" />
    </el-card>

    <!-- CPU 采样 -->
    <el-card shadow="never" class="mb-4">
      <template #header>
        <div class="flex items-center gap-2 flex-wrap">
          <span>CPU 采样（函数级热点）</span>
          <el-select v-model="profileWorker" class="!field-w-40" placeholder="目标 Worker" clearable @focus="loadWorkers">
            <el-option label="当前进程" value="" />
            <el-option label="全部 Worker" value="all" />
            <el-option v-for="w in workerList" :key="w.id" :label="`${w.id} (${w.lang})`" :value="w.id" />
          </el-select>
          <el-select v-model="profileSeconds" class="!field-w-28">
            <el-option v-for="s in [5, 10, 30, 60]" :key="s" :label="`${s} 秒`" :value="s" />
          </el-select>
          <el-button type="primary" @click="runProfile(false)" :loading="profileLoading" :disabled="!supportsCpuProfile">开始采样</el-button>
          <el-button @click="runProfile(true)" :loading="profileLoading" :disabled="!supportsCpuProfile">采样并下载原始文件</el-button>
        </div>
      </template>
      <div v-if="profileLoading" class="text-sm text-gray-500 mb-2">采样中，将阻塞 {{ profileSeconds }} 秒后返回...</div>
      <template v-if="profileResults.length">
        <div v-for="(pr, idx) in profileResults" :key="idx" :class="idx > 0 ? 'mt-4 pt-4 border-t' : ''">
          <div class="text-sm text-gray-500 mb-2">
            <template v-if="pr.error"><span class="text-red-500">{{ pr.workerId || 'unknown' }}: {{ pr.error }}</span></template>
            <template v-else>worker: {{ pr.workerId }} · 样本 {{ pr.totalSamples }} · GC {{ pr.special?.gcPct ?? '—' }}%<span v-if="pr.special?.idlePct != null"> · 空闲 {{ pr.special.idlePct }}%</span><span v-if="pr.cpuMs != null"> · 累计 CPU {{ pr.cpuMs.toFixed(1) }}ms</span></template>
          </div>
          <VirtualTable v-if="pr.hot" :data="pr.hot" border max-height="min(500px, 50dvh)">
            <VirtualTableColumn label="自身占比" width="160" align="left">
              <template #default="{ row }">
                <el-progress :percentage="Math.min(100, row.pct)" :stroke-width="14" :format="() => row.pct + '%'" :status="row.pct > 30 ? 'exception' : row.pct > 10 ? 'warning' : ''" />
              </template>
            </VirtualTableColumn>
            <VirtualTableColumn label="耗时(ms)" width="100" align="right" prop="ms"  show-overflow-tooltip/>
            <VirtualTableColumn label="函数" min-width="220" prop="fn" show-overflow-tooltip>
              <template #default="{ row }"><span class="font-mono text-sm">{{ row.fn }}</span></template>
            </VirtualTableColumn>
            <VirtualTableColumn label="位置" min-width="320" show-overflow-tooltip>
              <template #default="{ row }">
                <span class="font-mono text-sm cursor-pointer" @click="copyText(row.loc)">{{ row.loc }}</span>
              </template>
            </VirtualTableColumn>
          </VirtualTable>
        </div>
      </template>
      <el-empty v-else-if="!profileLoading" description="选择目标 Worker 后开始采样" :image-size="60" />
    </el-card>

    <!-- AI 诊断 Key（管理 diag key，仅超管；仅有诊断查看权限的普通角色看不到） -->
    <el-card v-if="isAdmin && supportsDiagKey" shadow="never">
      <template #header>
        <div class="flex items-center gap-2">
          <span>AI 诊断接入</span>
          <el-button @click="loadKey" :disabled="!supportsDiagKey">读取 Key</el-button>
          <el-button v-if="!diagKey" type="primary" @click="regenerateKey" :loading="keyLoading" :disabled="!supportsDiagKey">生成 Key</el-button>
          <el-popconfirm v-else title="重置后旧 Key 立即失效，确定？" width="260" :disabled="!supportsDiagKey" @confirm="regenerateKey">
            <template #reference>
              <el-button type="danger" plain :loading="keyLoading" :disabled="!supportsDiagKey">重置 Key</el-button>
            </template>
          </el-popconfirm>
        </div>
      </template>
      <el-alert type="warning" :closable="false" show-icon class="mb-3">
        免登录公开通道：持 Key 者可拉取生产内部状态并触发 CPU 采样。默认关闭，需后端设 MON_DIAG_PUBLIC_ENABLED=true 才生效；Key 走请求头 X-Diag-Key（勿放进 URL），泄露后立即重置。
      </el-alert>
      <template v-if="diagKey">
        <div class="mb-3 flex items-center gap-2">
          <span class="text-sm text-gray-500">诊断 Key:</span>
          <span class="font-mono text-sm">{{ keyVisible ? diagKey : diagKey.slice(0, 10) + '****' }}</span>
          <el-button text @click="keyVisible = !keyVisible">{{ keyVisible ? '隐藏' : '显示' }}</el-button>
          <el-button text @click="copyText(diagKey)">复制</el-button>
        </div>
        <template v-if="supportsDiagPrompt">
          <div class="mb-2 text-sm text-gray-500">把下面这段话发给 AI（含入口 URL 和 Key），它就能自助拉取数据分析性能问题：</div>
          <el-input type="textarea" :rows="6" :model-value="aiPrompt" readonly class="font-mono" />
          <el-button class="mt-2" @click="copyText(aiPrompt)">复制提示词</el-button>
        </template>
      </template>
      <el-empty v-else description="未配置 Key，AI 诊断接口处于关闭状态" :image-size="60" />
    </el-card>
  </div>
</template>

<script setup>
import { ref, computed, onMounted } from 'vue'
import { ElMessage } from 'element-plus'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as httpApis from '@/admin/libs/http_api.js'
import { backendId, customUrl, getBaseApi } from '@/shared/libs/backend_config.js'
import { hasRole } from '@/admin/libs/permission.js'
import { copyToClipboard as copyToClipboardShared } from '@/admin/libs/modal.js'
import { createProfileDownload } from './profile_download.js'

// 复制到剪贴板（qadmin libs 无封装，内联实现）
// [人工决策-2026-08-05 10:52:31] 复制收口到 admin/libs/modal.js 的 copyToClipboard(底层 shared/libs/clipboard.js):
// 原先此处裸调 navigator.clipboard.writeText, 无 execCommand 兜底、不识别内嵌页权限失败
const copyText = (text) => copyToClipboardShared(text, { silent: true })

// 支持矩阵：8 个内置后端均已实现 diag 路由（index/realtime/report/workers/diag-key）
// Go 返回函数热点及原生 pprof；其他后端保留各自的原始格式。
// 自定义后端(customUrl)backendId 未知 → 按钮放开供手动尝试；自动请求另由 onMounted 的 isCustomBackend 守卫拦住
const ALL_BUILTIN = ['nest', 'go', 'rust', 'php', 'py', 'java', 'kotlin', 'cs']
const FULL_CPU_PROFILE = ['go', 'nest', 'py', 'java', 'kotlin', 'cs']
const supportsRealtime = computed(() => !!customUrl.value || ALL_BUILTIN.includes(backendId.value))
const supportsCpuProfile = computed(() => !!customUrl.value || ALL_BUILTIN.includes(backendId.value))
const supportsDiagKey = computed(() => !!customUrl.value || ALL_BUILTIN.includes(backendId.value))
const supportsDiagPrompt = computed(() => !!customUrl.value || ALL_BUILTIN.includes(backendId.value))
const knownUnsupported = computed(() => !customUrl.value && !ALL_BUILTIN.includes(backendId.value))
// limited：Rust/PHP 的 CPU 采样仍为降级形态。
const limitedSupport = computed(() => !customUrl.value && ALL_BUILTIN.includes(backendId.value) && !FULL_CPU_PROFILE.includes(backendId.value))
// 未知后端：customUrl 覆盖 baseURL 但不改 backendId，可能是 nest 也可能不是 → 不自动请求(避免挂载 404)，但按钮可点供手动尝试
const isCustomBackend = computed(() => !!customUrl.value)
const backendHintText = computed(() => knownUnsupported.value
  ? '此功能仅内置后端提供，当前后端无此接口，操作已禁用。'
  : limitedSupport.value
    ? '当前后端支持诊断与 Key 管理；CPU 采样为降级形态，完整热点采样可切换 Go/NestJS/Python/Java/Kotlin/C#。'
    : '当前为自定义后端地址，若非受支持后端则诊断接口不可用。已停止自动请求；如确为受支持后端，可手动点各按钮。')
// diag key 管理后端锁超管(留意点2)，前端同步：非超管不拉取、不展示 Key 管理卡片
const isAdmin = computed(() => hasRole('admin'))
// 二级指标卡：跨后端字段名不同，自适应展示真实信号（避免新后端只显示"不适用"）
// - Node(nest): eventLoopUtilization 0-1（事件循环利用率，>0.9 主线程被同步代码占满）
// - JVM(java/kotlin): processCpuLoad 0-1（系统侧 CPU 负载，全核归一）
// - asyncio/Workerman(py/php): eventLoopLagMs（事件循环/同步阻塞延迟，ms）
// - go/rust: 三者皆无 → null，显示"不适用"（运行模型无对应指标）
const secondaryMetric = computed(() => {
  const r = realtime.value
  if (!r) return null
  if (Number.isFinite(r.eventLoopUtilization)) {
    const v = r.eventLoopUtilization
    return { label: '事件循环利用率 ELU（>0.9 主线程被同步代码占满）', value: v, text: String(v), danger: v > 0.9, warn: v > 0.7 }
  }
  if (Number.isFinite(r.processCpuLoad)) {
    const v = r.processCpuLoad
    return { label: '系统 CPU 负载 processCpuLoad（全核归一 0-1，JVM 无事件循环）', value: v, text: String(v), danger: v > 0.9, warn: v > 0.7 }
  }
  if (Number.isFinite(r.eventLoopLagMs)) {
    const v = r.eventLoopLagMs
    return { label: '事件循环延迟 eventLoopLagMs（ms，越大主线程越忙）', value: v, text: `${v} ms`, danger: v > 200, warn: v > 50 }
  }
  return { label: '事件循环利用率 ELU', value: null, text: '不适用', danger: false, warn: false }
})
const secondaryMetricClass = computed(() => {
  const m = secondaryMetric.value
  if (!m || m.value === null) return 'text-gray-400'
  if (m.danger) return 'text-red-500'
  if (m.warn) return 'text-orange-500'
  return ''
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
  const params = { seconds: profileSeconds.value, top: 50, ...(withRaw ? { format: 'raw' } : {}), ...(profileWorker.value ? { worker: profileWorker.value } : {}) }
  const res = await httpApis.runMonCpuProfileApi(params)
  profileLoading.value = false
  if (!res) return
  const data = res.data
  profileResults.value = Array.isArray(data.results) ? data.results : [data]
  if (withRaw) {
    for (const r of profileResults.value) {
      if (!r.raw) continue
      const { blob, extension } = createProfileDownload(r)
      const a = document.createElement('a')
      a.href = URL.createObjectURL(blob)
      a.download = `${r.workerId}_${Date.now()}.${extension}`
      a.click()
      URL.revokeObjectURL(a.href)
    }
  }
}

// ========== AI 诊断 Key ==========
const diagKey = ref(null)
const keyVisible = ref(false)
const keyLoading = ref(false)

const aiPrompt = computed(() => {
  // 入口基址跟随当前后端：getBaseApi() 返回各后端前缀(/dev-api、/api-go、/api-rust 或 customUrl)，相对前缀用 origin 补成绝对 URL 供外部 AI 直连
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

// 重置态的二次确认在模板的 popconfirm 上（首次「生成 Key」无需确认，故两个按钮各自把关）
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
  const d = Math.floor(sec / 86400), h = Math.floor((sec % 86400) / 3600), m = Math.floor((sec % 3600) / 60)
  return d > 0 ? `${d}d ${h}h ${m}m` : `${h}h ${m}m`
}

onMounted(() => {
  // 确定不支持 或 自定义后端(未知) 都不自动请求；自定义后端由用户手动触发
  if (!supportsRealtime.value || isCustomBackend.value) return
  loadRealtime()
  if (isAdmin.value && supportsDiagKey.value) loadKey()
})
</script>

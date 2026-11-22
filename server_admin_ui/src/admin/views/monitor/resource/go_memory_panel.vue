<template>
  <div class="mb-4 rounded border border-solid border-[var(--t-border)] p-3 min-h-40" v-loading="loading">
    <div class="flex flex-wrap items-center gap-2 mb-2">
      <span class="font-bold">Go 内存软上限</span>
      <el-button icon="Refresh" :disabled="saving" @click="reload">重新读取</el-button>
      <el-button type="primary" :loading="saving" :disabled="!loaded || !valid || !dirty" @click="save">保存并生效</el-button>
    </div>
    <div class="flex flex-wrap items-center gap-2">
      <el-radio-group v-model="followStartup" :disabled="!loaded || saving">
        <el-radio-button :value="true">跟随启动配置</el-radio-button>
        <el-radio-button :value="false">指定上限</el-radio-button>
      </el-radio-group>
      <div v-if="!followStartup" class="flex items-center gap-2">
        <el-input-number v-model="limitMiB" :min="1" :precision="0" :step="256" :disabled="!loaded || saving" class="!field-w-44" aria-label="Go 内存软上限 MiB" />
        <span>MiB<span v-if="valid && limitMiB"> ({{ (limitMiB / 1024).toFixed(2) }} GiB)</span></span>
      </div>
    </div>
    <div class="mt-3 flex flex-wrap items-center gap-2 min-h-8">
      <span class="font-bold">推荐起点：</span>
      <CopyText v-if="recommendation.limitMiB !== null" :value="`${recommendation.limitMiB} MiB (${(recommendation.limitMiB / 1024).toFixed(2)} GiB)`" />
      <span v-else class="text-t-muted">暂不可用</span>
      <el-button :disabled="!loaded || saving || statusError || recommendation.limitMiB === null" @click="useRecommendation">使用推荐值</el-button>
      <span class="text-sm text-t-secondary">仅填入，保存后才生效</span>
    </div>
    <p class="text-sm text-t-secondary my-2">{{ recommendation.reason }}这是保守起点，请结合高峰 CPU、GC 和内存观察调整。</p>
    <div v-for="row in recommendation.rows" :key="row.id" class="flex flex-wrap gap-x-4 gap-y-1 text-sm my-1">
      <CopyText :value="row.name" />
      <span>{{ row.constrained ? '有效内存（受容器配额限制）' : '服务器内存' }}：<CopyText :value="formatUsed(row.total)" /></span>
      <span>当前可用：<CopyText :value="formatUsed(row.available)" /></span>
      <span>同机 Go 进程：{{ row.peers }}</span>
    </div>
    <p v-if="recommendation.rows.length > 1" class="text-sm text-t-secondary my-2">全部 Go 进程共用同一配置，推荐值取各进程预算中的最低值。</p>
    <p class="text-sm text-t-secondary my-2">保存后在线生效并在重启后保留，应用于本环境全部 Go 进程。</p>
    <p class="text-sm text-t-secondary my-2">软上限不等于进程内存硬限制；设得过低会增加 GC 和 CPU 开销，请为系统及其他服务留出内存。</p>
    <div v-if="!loaded && !loading" class="text-sm text-red-500">配置读取失败，请重新读取后再保存。</div>
    <div v-if="statusError" class="text-sm text-red-500">进程状态读取失败，请刷新后核对实际生效值。</div>
    <div v-else-if="goWorkers.length === 0" class="text-sm text-t-muted">暂无在线 Go 进程，保存的配置将在 Go 启动后生效。</div>
    <div v-for="worker in goWorkers" :key="worker.id" class="flex flex-wrap gap-x-4 gap-y-1 text-sm mt-2">
      <CopyText :value="`${worker.hostname} · PID ${worker.pid}`" />
      <span>实际生效：<CopyText :value="formatLimit(metrics[worker.id]?.memory?.goSoftLimit)" /></span>
      <span>启动配置：<CopyText :value="formatLimit(metrics[worker.id]?.memory?.goStartupSoftLimit)" /></span>
      <span>Go 管理内存：<CopyText :value="formatUsed(metrics[worker.id]?.memory?.goManaged)" /></span>
      <span :class="applied(worker) ? 'text-green-600' : 'text-t-muted'">{{ applied(worker) ? '已生效' : '等待进程上报生效值' }}</span>
    </div>
  </div>
</template>

<script setup>
import { computed, onMounted, onUnmounted, ref } from 'vue'
import { ElMessage } from 'element-plus'

import CopyText from '@/admin/components/CopyText/index.vue'
import { getGoMemoryConfigApi, saveGoMemoryConfigApi, getMonWorkerMetricsApi } from '@/admin/libs/http_api.js'
import { recommendGoMemory } from './go_memory_recommendation.js'

const props = defineProps({ workers: { type: Array, default: null }, metrics: { type: Object, default: null } })
const emit = defineEmits(['saved'])
const loading = ref(false)
const saving = ref(false)
const loaded = ref(false)
const savedLimitMiB = ref(null)
const limitMiB = ref(null)
const followStartup = ref(true)
const snapshot = ref({ workers: [], metrics: {} })
const statusError = ref(false)
const metrics = computed(() => props.metrics ?? snapshot.value.metrics)
const goWorkers = computed(() => (props.workers ?? snapshot.value.workers).filter(worker => worker.lang === 'go'))
const recommendation = computed(() => recommendGoMemory(goWorkers.value, metrics.value))
const useRecommendation = () => {
  const current = recommendGoMemory(goWorkers.value, metrics.value)
  if (!loaded.value || saving.value || statusError.value) return
  if (current.limitMiB === null) { ElMessage.warning(current.reason); return }
  followStartup.value = false
  limitMiB.value = current.limitMiB
}
let statusTimer = null
let statusLoading = false
const loadStatus = async () => {
  if (props.workers !== null || statusLoading) return
  statusLoading = true
  try {
    const response = await getMonWorkerMetricsApi()
    statusError.value = response?.code !== 200
    if (!statusError.value) snapshot.value = response.data
  } catch (error) {
    console.error(error)
    statusError.value = true
  } finally { statusLoading = false }
}
const valid = computed(() => followStartup.value || (Number.isSafeInteger(limitMiB.value) && limitMiB.value > 0 && limitMiB.value <= Math.floor(Number.MAX_SAFE_INTEGER / 1048576)))
const dirty = computed(() => (followStartup.value ? 0 : limitMiB.value) !== savedLimitMiB.value)
const formatLimit = bytes => bytes == null ? '尚未上报' : bytes === 0 ? '未设置上限' : `${bytes / 1048576} MiB`
const formatUsed = bytes => bytes == null ? '尚未上报' : `${(bytes / 1048576).toFixed(0)} MiB`
const applied = worker => {
  const memory = metrics.value[worker.id]?.memory
  if (statusError.value || !loaded.value || memory?.goSoftLimit == null || memory?.goStartupSoftLimit == null) return false
  return memory.goSoftLimit === (savedLimitMiB.value === 0 ? memory.goStartupSoftLimit : savedLimitMiB.value * 1048576)
}
const loadConfig = async () => {
  if (loading.value || saving.value) return
  loading.value = true
  loaded.value = false
  const response = await getGoMemoryConfigApi()
  if (response?.code === 200) {
    savedLimitMiB.value = response.data.limitMiB
    followStartup.value = response.data.limitMiB === 0
    limitMiB.value = response.data.limitMiB || null
    loaded.value = true
  }
  loading.value = false
}
const save = async () => {
  if (saving.value || !loaded.value || !valid.value) return
  saving.value = true
  const response = await saveGoMemoryConfigApi({ limitMiB: followStartup.value ? 0 : limitMiB.value })
  if (response?.code === 200) {
    savedLimitMiB.value = response.data.limitMiB
    ElMessage.success('配置已保存，请查看各进程实际生效值')
    emit('saved')
    await loadStatus()
  }
  saving.value = false
}
const reload = () => Promise.all([loadConfig(), loadStatus()])
onMounted(() => {
  reload()
  if (props.workers === null) statusTimer = setInterval(loadStatus, 5000)
})
onUnmounted(() => clearInterval(statusTimer))
</script>

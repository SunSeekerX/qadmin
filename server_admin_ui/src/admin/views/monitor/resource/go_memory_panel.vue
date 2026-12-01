<template>
  <div v-loading="loading" class="flex flex-col gap-3 min-h-40">
    <AdminFilterBar @submit="save">
      <template #quick>
        <span class="font-semibold text-[var(--el-text-color-primary)]">Go 内存软上限</span>
        <span v-if="workers === null" class="text-[var(--el-text-color-secondary)]">{{ streamLabel }}</span>
        <AdminStatusDot
          :type="dirty ? 'warning' : loaded ? 'success' : 'danger'"
          :label="dirty ? '有未保存修改' : loaded ? '已同步' : '未加载'"
        />
      </template>

      <template #headerRight>
        <el-button icon="Refresh" :loading="loading" :disabled="saving" @click="reload">重新读取</el-button>
        <el-button type="primary" :loading="saving" :disabled="!loaded || !valid || !dirty" @click="save">保存并生效</el-button>
      </template>

      <el-radio-group v-model="followStartup" :disabled="!loaded || saving">
        <el-radio-button :value="true">跟随启动配置</el-radio-button>
        <el-radio-button :value="false">指定上限</el-radio-button>
      </el-radio-group>

      <div v-if="!followStartup" class="flex items-center gap-2">
        <el-input-number
          v-model="limitMiB"
          :min="1"
          :precision="0"
          :step="256"
          :disabled="!loaded || saving"
          data-filter-ignore
          class="!field-w-44"
          aria-label="Go 内存软上限 MiB"
        />
        <span class="tabular-nums">MiB<span v-if="valid && limitMiB"> ({{ (limitMiB / 1024).toFixed(2) }} GiB)</span></span>
      </div>

      <template #actions>
        <span class="text-[var(--el-text-color-secondary)]">推荐起点：</span>
        <CopyText
          v-if="recommendation.limitMiB !== null"
          :value="`${recommendation.limitMiB} MiB (${(recommendation.limitMiB / 1024).toFixed(2)} GiB)`"
          class="font-mono"
        />
        <span v-else class="text-[var(--el-text-color-placeholder)]">暂不可用</span>
        <el-button :disabled="!loaded || saving || statusError || recommendation.limitMiB === null" @click="useRecommendation">使用推荐值</el-button>
      </template>
    </AdminFilterBar>

    <el-alert v-if="!loaded && !loading" title="配置读取失败，请重新读取后再保存。" type="error" :closable="false" show-icon />
    <el-alert v-if="statusError" title="进程状态读取失败，请刷新后核对实际生效值。" type="error" :closable="false" show-icon />
    <el-alert v-if="recommendation.limitMiB === null && recommendation.reason" :title="recommendation.reason" type="warning" :closable="false" show-icon />

    <section class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] overflow-hidden">
      <header class="flex flex-wrap items-center justify-between gap-2 px-3.5 py-2 border-0 border-b border-solid border-[var(--el-border-color-extra-light)] bg-[var(--el-fill-color-lighter)]">
        <h4 class="m-0 font-semibold text-[var(--el-text-color-primary)]">在线 Go 进程 ({{ goWorkers.length }})</h4>
      </header>
      <div class="p-3">
        <VirtualTable v-if="goWorkers.length" :data="goWorkers" row-key="id" border>
          <VirtualTableColumn label="进程" min-width="220">
            <template #default="{ row }"><CopyText :value="`${row.hostname} · PID ${row.pid}`" class="font-mono" nowrap /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="实际生效" width="150" align="right">
            <template #default="{ row }"><CopyText :value="formatLimit(metrics[row.id]?.memory?.goSoftLimit)" class="font-mono tabular-nums" /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="启动配置" width="150" align="right">
            <template #default="{ row }"><CopyText :value="formatLimit(metrics[row.id]?.memory?.goStartupSoftLimit)" class="font-mono tabular-nums" /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="Go 管理内存" width="150" align="right">
            <template #default="{ row }"><CopyText :value="formatUsed(metrics[row.id]?.memory?.goManaged)" class="font-mono tabular-nums" /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="生效状态" width="175">
            <template #default="{ row }">
              <AdminStatusDot :type="applied(row) ? 'success' : 'warning'" :label="applied(row) ? '已生效' : '等待进程上报'" />
            </template>
          </VirtualTableColumn>
        </VirtualTable>
        <div v-else-if="!statusError" class="py-5 text-center text-sm text-[var(--el-text-color-secondary)] select-none">暂无在线 Go 进程</div>
      </div>
    </section>

    <section v-if="recommendation.rows.length" class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] overflow-hidden">
      <header class="flex flex-wrap items-center justify-between gap-2 px-3.5 py-2 border-0 border-b border-solid border-[var(--el-border-color-extra-light)] bg-[var(--el-fill-color-lighter)]">
        <h4 class="m-0 font-semibold text-[var(--el-text-color-primary)]">服务器内存参考</h4>
      </header>
      <div class="p-3">
        <VirtualTable :data="recommendation.rows" row-key="id" border>
          <VirtualTableColumn label="节点 / 进程" min-width="220">
            <template #default="{ row }"><CopyText :value="row.name" class="font-mono" nowrap /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="内存口径" width="180">
            <template #default="{ row }">{{ row.constrained ? '有效内存（容器配额）' : '服务器内存' }}</template>
          </VirtualTableColumn>
          <VirtualTableColumn label="总内存" width="140" align="right">
            <template #default="{ row }"><CopyText :value="formatUsed(row.total)" class="font-mono tabular-nums" /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="当前可用" width="140" align="right">
            <template #default="{ row }"><CopyText :value="formatUsed(row.available)" class="font-mono tabular-nums" /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="同机 Go 进程" width="130" align="right">
            <template #default="{ row }"><span class="tabular-nums">{{ row.peers }}</span></template>
          </VirtualTableColumn>
        </VirtualTable>
      </div>
    </section>
  </div>
</template>

<script setup>
import { computed, onBeforeUnmount, onMounted, ref, watch } from 'vue'
import { ElMessage } from 'element-plus'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { getGoMemoryConfigApi, getMonWorkerMetricsApi, saveGoMemoryConfigApi } from '@/admin/libs/http_api.js'
import { recommendGoMemory } from './go_memory_recommendation.js'
import { applyWorkerMetrics } from './worker_metrics.js'
import { useDashboardStream } from '@/admin/libs/use_dashboard_stream.js'
import useUserStore from '@/admin/store/modules/user.js'
import { getBaseApi } from '@/shared/libs/backend_config.js'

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
const goWorkers = computed(() => (props.workers ?? snapshot.value.workers).filter((worker) => worker.lang === 'go'))
const recommendation = computed(() => recommendGoMemory(goWorkers.value, metrics.value))

const useRecommendation = () => {
  const current = recommendGoMemory(goWorkers.value, metrics.value)
  if (!loaded.value || saving.value || statusError.value) return
  if (current.limitMiB === null) { ElMessage.warning(current.reason); return }
  followStartup.value = false
  limitMiB.value = current.limitMiB
}

let statusLoading = false
let sessionEpoch = 0, statusRevision = 0
const loadStatus = async () => {
  if (props.workers !== null || statusLoading) return
  statusLoading = true
  const epoch = sessionEpoch, revision = ++statusRevision
  try {
    const response = await getMonWorkerMetricsApi()
    if (epoch !== sessionEpoch || revision !== statusRevision) return
    statusError.value = response?.code !== 200
    if (!statusError.value) snapshot.value = response.data
  } catch (error) {
    if (epoch !== sessionEpoch || revision !== statusRevision) return
    console.error(error)
    statusError.value = true
  } finally { if (revision === statusRevision) statusLoading = false }
}

const valid = computed(() => followStartup.value || (Number.isSafeInteger(limitMiB.value) && limitMiB.value > 0 && limitMiB.value <= Math.floor(Number.MAX_SAFE_INTEGER / 1048576)))
const dirty = computed(() => (followStartup.value ? 0 : limitMiB.value) !== savedLimitMiB.value)
const formatLimit = (bytes) => bytes == null ? '尚未上报' : bytes === 0 ? '未设置上限' : `${bytes / 1048576} MiB`
const formatUsed = (bytes) => bytes == null ? '尚未上报' : `${(bytes / 1048576).toFixed(0)} MiB`
const applied = (worker) => {
  const memory = metrics.value[worker.id]?.memory
  if (statusError.value || !loaded.value || memory?.goSoftLimit == null || memory?.goStartupSoftLimit == null) return false
  return memory.goSoftLimit === (savedLimitMiB.value === 0 ? memory.goStartupSoftLimit : savedLimitMiB.value * 1048576)
}

const loadConfig = async () => {
  if (loading.value || saving.value) return
  const epoch = sessionEpoch
  loading.value = true
  loaded.value = false
  const response = await getGoMemoryConfigApi()
  if (epoch !== sessionEpoch) return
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
  const epoch = sessionEpoch
  saving.value = true
  const response = await saveGoMemoryConfigApi({ limitMiB: followStartup.value ? 0 : limitMiB.value })
  if (epoch !== sessionEpoch) return
  if (response?.code === 200) {
    savedLimitMiB.value = response.data.limitMiB
    ElMessage.success('配置已保存，请查看各进程实际生效值')
    emit('saved')
    await loadStatus()
  }
  saving.value = false
}

const reload = () => Promise.all([loadConfig(), loadStatus()])
const user = useUserStore()
const { state: streamState, label: streamLabel } = useDashboardStream(data => {
  if (!data.cluster) return
  statusRevision++
  statusLoading = false
  applyWorkerMetrics(snapshot.value, data.cluster)
  statusError.value = false
}, {
  token: () => user.token,
  source: getBaseApi,
  enabled: () => props.workers === null,
  url: '/monitor/dashboard/worker-stream',
  reset: () => {
    sessionEpoch++; statusRevision++; statusLoading = false
    snapshot.value = { workers: [], metrics: {} }
    statusError.value = false; loading.value = false; saving.value = false; loaded.value = false
    if (user.token) void loadConfig()
  },
})
watch(streamState, state => { if (props.workers === null) statusError.value = ['error', 'reconnecting'].includes(state) })
onBeforeUnmount(() => { sessionEpoch++; statusRevision++ })
onMounted(() => { void reload() })
</script>

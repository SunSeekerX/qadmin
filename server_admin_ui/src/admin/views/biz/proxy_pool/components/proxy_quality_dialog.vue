<template>
  <el-dialog v-model="visible" :title="`质量检测报告 - ${proxyName}`" :width="isMobile ? '95%' : '700px'" destroy-on-close>
    <div v-if="loading" class="text-center py-12">
      <el-icon class="is-loading text-3xl"><Refresh /></el-icon>
      <div class="text-t-muted mt-3">正在检测中，请稍候...</div>
    </div>
    <div v-else-if="error" class="text-center py-12">
      <div class="text-red-400 text-lg">检测失败</div>
      <div class="text-t-muted mt-2">{{ error }}</div>
    </div>
    <div v-else-if="result">
      <div class="flex items-center justify-between p-4 bg-t-surface-alt rounded-lg mb-4">
        <div>
          <div class="text-lg font-bold">{{ result.summary }}</div>
          <div class="text-sm text-t-secondary mt-1">
            <span v-if="result.exitIp" class="cursor-pointer" @click="copy(result.exitIp)" title="点击复制">出口 IP: {{ result.exitIp }}</span>
            <span v-if="result.exitRegion" class="ml-3 cursor-pointer" @click="copy(result.exitRegion)" title="点击复制">地区: {{ result.exitRegion }}</span>
            <span v-if="result.baseLatencyMs" class="ml-3">基础延迟: {{ result.baseLatencyMs }}ms</span>
          </div>
          <div class="text-sm text-t-muted mt-1">检测时间: {{ formatDateTime(result.checkedAt) }}</div>
        </div>
        <div class="text-center">
          <div class="text-4xl font-bold" :class="gradeColorClass">{{ result.grade }}</div>
          <div class="text-lg text-t-secondary">{{ result.score }} 分</div>
        </div>
      </div>
      <VirtualTable :data="result.items" border max-height="min(400px, 50dvh)">
        <VirtualTableColumn prop="target" label="检测项" width="160">
          <template #default="{ row }">{{ qualityTargetLabels[row.target] }}</template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" width="100">
          <template #default="{ row }">
            <span :class="tag({ type: qualityStatusType[row.status] })">{{ qualityStatusLabel[row.status] }}</span>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="HTTP" width="80">
          <template #default="{ row }">
            <span v-if="row.httpStatus">{{ row.httpStatus }}</span>
            <span v-else class="text-t-muted">-</span>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn semantic="duration" label="延迟" width="100">
          <template #default="{ row }">{{ row.latencyMs }}ms</template>
        </VirtualTableColumn>
        <VirtualTableColumn prop="message" label="说明" show-overflow-tooltip />
      </VirtualTable>
    </div>
  </el-dialog>
</template>

<script setup>
import { computed, ref } from 'vue'
import { Refresh } from '@element-plus/icons-vue'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import useAppStore from '@/admin/store/modules/app.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import * as httpApis from '../http_api.js'
import { copy } from '../tools.js'

defineProps({
  isMobile: { type: Boolean, default: false },
})

const appStore = useAppStore()
const { tag } = useTablePopper(computed(() => appStore.size))

const visible = ref(false)
const proxyName = ref('')
const result = ref(null)
const loading = ref(false)
const error = ref('')
let qualitySeq = 0

const qualityTargetLabels = { base_connectivity: '基础连通性', openai: 'OpenAI', anthropic: 'Anthropic', gemini: 'Gemini', codex: 'Codex' }
const qualityStatusType = { pass: 'success', warn: 'warning', fail: 'danger' }
const qualityStatusLabel = { pass: '通过', warn: '告警', fail: '失败' }

const gradeColorClass = computed(() => {
  const g = result.value?.grade
  if (g === 'A') return 'text-green-500'
  if (g === 'B') return 'text-blue-500'
  if (g === 'C') return 'text-yellow-500'
  return 'text-red-500'
})

const open = async (row) => {
  const seq = ++qualitySeq
  proxyName.value = row.name
  result.value = null
  error.value = ''
  loading.value = true
  visible.value = true
  const res = await httpApis.checkProxyQualityApi(row.id)
  if (seq !== qualitySeq) return
  loading.value = false
  if (res.data) {
    result.value = res.data
  } else {
    error.value = res.msg ?? '质量检测失败'
  }
}

defineExpose({ open })
</script>

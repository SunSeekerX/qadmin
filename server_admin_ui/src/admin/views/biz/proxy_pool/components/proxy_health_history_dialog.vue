<template>
  <el-dialog v-model="visible" :width="isMobile ? '95%' : '700px'" destroy-on-close>
    <template #header>
      <div class="flex flex-wrap items-center justify-between gap-2">
        <span>健康检查历史 - {{ proxyName }}</span>
        <el-button v-if="list.length && hasPermiOr(['biz:proxy:remove'])" type="danger" plain @click="handleClear">清除历史</el-button>
      </div>
    </template>
    <div>
      <div v-if="loading" class="text-center py-8">
        <el-icon class="is-loading text-2xl"><Refresh /></el-icon>
      </div>
      <div v-else-if="loadError" class="text-center py-8 text-red-400">加载失败</div>
      <div v-else-if="!list.length" class="text-center py-8 text-t-muted">暂无检查记录</div>
      <el-timeline v-else>
        <el-timeline-item v-for="(item, idx) in list" :key="idx" :timestamp="formatDateTime(item.time)" placement="top" :type="item.healthy ? 'success' : 'danger'">
          <div class="flex items-center gap-2">
            <el-tag :type="item.healthy ? 'success' : 'danger'">{{ item.healthy ? '健康' : '异常' }}</el-tag>
            <span v-if="item.latencyMs" class="text-sm text-t-secondary">{{ item.latencyMs }}ms</span>
            <el-tag v-if="item.statusCode" type="info">{{ item.statusCode }}</el-tag>
          </div>
          <div v-if="item.error" class="text-sm text-red-500 mt-1">{{ item.error }}</div>
          <div v-if="item.request" class="text-sm text-t-muted mt-1">{{ item.request.method }} {{ item.request.url }} via {{ item.request.proxy }}</div>
        </el-timeline-item>
      </el-timeline>
    </div>
  </el-dialog>
</template>

<script setup>
import { ref } from 'vue'
import { Refresh } from '@element-plus/icons-vue'
import { ElMessage } from 'element-plus'

import { formatDateTime } from '@/shared/libs/lib.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import * as httpApis from '../http_api.js'

defineProps({
  isMobile: { type: Boolean, default: false },
})

const visible = ref(false)
const loading = ref(false)
const loadError = ref(false)
const list = ref([])
const proxyName = ref('')
const proxyId = ref(null)

const open = async (row) => {
  proxyName.value = row.name
  proxyId.value = row.id
  visible.value = true
  loading.value = true
  loadError.value = false
  list.value = []
  const res = await httpApis.getProxyHealthHistoryApi(row.id)
  loading.value = false
  if (res.code === 200) {
    list.value = res.data ?? []
  } else {
    loadError.value = true
  }
}

const handleClear = async () => {
  const res = await httpApis.clearProxyHealthHistoryApi(proxyId.value)
  if (res.code === 200) {
    list.value = []
    ElMessage.success('已清除')
  }
}

defineExpose({ open })
</script>

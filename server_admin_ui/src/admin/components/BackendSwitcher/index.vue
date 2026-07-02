<template>
  <div>
    <el-dropdown trigger="click" max-height="400" @command="handleSwitch" @visible-change="onDropdownOpen">
      <div class="flex items-center gap-1 px-1 h-full">
        <span class="text-sm font-bold" :style="{ color: displayColor }">{{ displayLabel }}</span>
        <span v-if="currentLatency != null" class="text-sm" :style="{ color: backendConfig.latencyColor(currentLatency) }">
          {{ backendConfig.formatLatency(currentLatency) }}
        </span>
      </div>
      <template #dropdown>
        <el-dropdown-menu>
          <el-dropdown-item
            v-for="item of backendConfig.BACKEND_OPTIONS"
            :key="item.id"
            :command="item.id"
            :disabled="!customUrl && item.id === backendId"
          >
            <div class="flex items-center justify-between w-full gap-3">
              <span class="font-bold" :style="{ color: item.color }">{{ item.label }}</span>
              <span class="text-sm" :style="{ color: backendConfig.latencyColor(latencyMap[item.id]) }">
                {{ backendConfig.formatLatency(latencyMap[item.id]) }}
              </span>
            </div>
          </el-dropdown-item>
          <div class="px-3 py-2 border-t border-gray-200">
            <div class="text-sm text-gray-500 mb-1">自定义后端地址</div>
            <div class="flex gap-1">
              <el-input
                v-model="urlInput"
                placeholder="http://ip:port/api"
                size="small"
                clearable
                @keyup.enter="applyCustomUrl"
                @clear="clearCustomUrl"
              />
              <el-button size="small" type="primary" @click="applyCustomUrl">确定</el-button>
            </div>
            <div v-if="customUrl" class="flex items-center justify-between text-sm mt-1">
              <span class="text-green-600 truncate">当前: {{ customUrl }}</span>
              <span v-if="latencyMap.custom != null" :style="{ color: backendConfig.latencyColor(latencyMap.custom) }">
                {{ backendConfig.formatLatency(latencyMap.custom) }}
              </span>
            </div>
          </div>
        </el-dropdown-menu>
      </template>
    </el-dropdown>
  </div>
</template>

<script setup>
import { ElMessage } from 'element-plus'

import * as backendConfig from '@/shared/libs/backend_config.js'
import { disconnectWebsocket, connectWebsocket } from '@/admin/libs/websocket.js'

const urlInput = ref(backendConfig.customUrl.value)

// 命名空间对象上的 ref 不会被模板自动解包，暴露成顶层绑定供模板使用
const customUrl = backendConfig.customUrl
const latencyMap = backendConfig.latencyMap
const backendId = backendConfig.backendId

const currentBackend = computed(
  () => backendConfig.BACKEND_OPTIONS.find((b) => b.id === backendConfig.backendId.value) || backendConfig.BACKEND_OPTIONS[0],
)

const displayLabel = computed(() => (backendConfig.customUrl.value ? 'Custom' : currentBackend.value.label))
const displayColor = computed(() => (backendConfig.customUrl.value ? '#E6A23C' : currentBackend.value.color))

const currentLatency = computed(() =>
  backendConfig.customUrl.value ? backendConfig.latencyMap.value.custom : backendConfig.latencyMap.value[backendConfig.backendId.value],
)

const onDropdownOpen = (visible) => {
  if (visible) backendConfig.refreshLatency()
}

// 切换后端无需刷新：request.js 的 baseURL 是函数形式每次请求实时求值
// 全后端统一 qadmin: 前缀 + 同一 JWT 密钥（dev 共享、生产配同值），登录态互通，切后端不需重新登录
const handleSwitch = (id) => {
  backendConfig.setCustomUrl('')
  urlInput.value = ''
  const target = backendConfig.BACKEND_OPTIONS.find((b) => b.id === id)
  backendConfig.setBackendId(id)
  disconnectWebsocket()
  connectWebsocket()
  ElMessage.success(`已切换到 ${target.label}`)
}

const applyCustomUrl = () => {
  const url = (urlInput.value || '').trim()
  if (!url) return clearCustomUrl()
  backendConfig.setCustomUrl(url)
  ElMessage.success(`后端地址已切换到 ${url}`)
  location.reload()
}

const clearCustomUrl = () => {
  backendConfig.setCustomUrl('')
  urlInput.value = ''
  ElMessage.success('已恢复默认后端地址')
  location.reload()
}
</script>

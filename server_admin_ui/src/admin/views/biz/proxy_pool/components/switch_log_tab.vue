<template>
  <div>
    <!-- 筛选 -->
    <div v-filter-scope="{ manual: 'auto' }" class="mb-4 flex flex-wrap gap-2">
      <el-select v-model="filterContext" placeholder="Context" clearable style="--admin-field-w: calc(130px * var(--admin-field-scale)); width: var(--admin-field-w)">
        <el-option v-for="ctx in contextKeys" :key="ctx" :label="ctx" :value="ctx" />
      </el-select>
      <el-select v-model="filterSource" placeholder="来源" clearable style="--admin-field-w: calc(130px * var(--admin-field-scale)); width: var(--admin-field-w)">
        <el-option v-for="(val, key) in SwitchSourceMap" :key="key" :label="val.label" :value="key" />
      </el-select>
      <el-select v-model="filterProxy" placeholder="代理" clearable style="--admin-field-w: calc(160px * var(--admin-field-scale)); width: var(--admin-field-w)">
        <el-option v-for="p in store.proxies" :key="p.id" :label="p.name" :value="p.id" />
      </el-select>
      <el-button type="primary" :icon="Search" @click="handleSearch">搜索</el-button>
      <el-button :icon="Refresh" @click="handleReset">重置</el-button>
    </div>

    <!-- 分页 -->
    <div v-if="store.switchLogsTotal > 0" class="my-1 flex justify-start">
      <el-pagination
        v-model:current-page="store.switchLogsPage"
        v-model:page-size="store.switchLogsPageSize"
        :total="store.switchLogsTotal"
        :page-sizes="pagePref.pageSizes"
        layout="total, sizes, prev, pager, next"
        @current-change="loadLogs"
        @size-change="(size) => { pagePref.savePageSize('proxy_pool:switch_log', size); loadLogs() }"
      />
    </div>

    <!-- 时间线 -->
    <div v-loading="store.switchLogsLoading">
      <el-alert v-if="store.switchLogsUnavailable" type="warning" :closable="false" title="切换日志暂不可用（ClickHouse）" />
      <el-timeline v-else-if="store.switchLogs.length">
        <el-timeline-item
          v-for="(log, idx) in store.switchLogs" :key="idx"
          :timestamp="formatTime(log.event_time)" placement="top"
          :type="getLogType(log.reason)"
        >
          <div class="flex items-center gap-2 flex-wrap">
            <el-tag :type="SwitchSourceMap[log.switch_source]?.type">{{ SwitchSourceMap[log.switch_source]?.label || log.switch_source }}</el-tag>
            <el-tag>{{ log.context_key }}</el-tag>
            <span class="font-mono text-sm">{{ proxyName(log.proxy_id_from) }}</span>
            <span class="text-t-muted">-></span>
            <span class="font-mono text-sm text-green-600">{{ proxyName(log.proxy_id_to) }}</span>
            <el-tag :type="reasonType(log.reason)">{{ log.reason }}</el-tag>
          </div>
          <div v-if="log.detail" class="text-sm text-t-muted mt-1">{{ log.detail }}</div>
        </el-timeline-item>
      </el-timeline>
      <div v-else class="text-center text-t-muted py-8">暂无切换日志</div>
    </div>
  </div>
</template>

<script setup>
import { ref, computed, onMounted } from 'vue'
import { Search, Refresh } from '@element-plus/icons-vue'

import { formatDateTime } from '@/shared/libs/lib.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { useProxyPoolStore } from '../store.js'
import { SwitchSourceMap } from '../tools.js'

const store = useProxyPoolStore()

const filterContext = ref('')
const filterSource = ref('')
const filterProxy = ref(null)

const contextKeys = computed(() => {
  const set = new Set()
  for (const log of store.switchLogs) set.add(log.context_key)
  return Array.from(set)
})

const proxyNameMap = computed(() => new Map(store.proxies.map(p => [String(p.id), p.name])))
const proxyName = (id) => proxyNameMap.value.get(String(id)) || `#${id}`

const formatTime = (t) => formatDateTime(t)

const getLogType = (reason) => {
  if (reason?.includes('failover')) return 'danger'
  return 'primary'
}

const reasonType = (reason) => {
  if (reason?.includes('failover')) return 'danger'
  if (reason?.includes('circuit')) return 'warning'
  return 'info'
}

const loadLogs = () => {
  const params = {}
  if (filterContext.value) params.contextKey = filterContext.value
  if (filterSource.value) params.switchSource = filterSource.value
  if (filterProxy.value) params.proxyId = filterProxy.value
  store.fetchSwitchLogs(params)
}

const handleSearch = () => {
  store.switchLogsPage = 1
  loadLogs()
}

const handleReset = () => {
  filterContext.value = ''
  filterSource.value = ''
  filterProxy.value = null
  store.switchLogsPage = 1
  loadLogs()
}

onMounted(() => loadLogs())
</script>

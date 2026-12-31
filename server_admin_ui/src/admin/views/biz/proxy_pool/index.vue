<template>
  <AdminTabPage :groups="navGroups" :active-tab="activeTab" @switch="switchTab">
    <template #stats>
      <el-alert v-if="store.initRefreshFailed" type="warning" :closable="false" class="mb-3"
        title="数据刷新失败，以下为上次成功获取的快照（非实时）" />
      <div class="flex flex-col lg:flex-row gap-4 mb-4">
        <div class="grid grid-cols-2 sm:grid-cols-4 gap-3 flex-1">
          <div class="bg-t-surface border rounded-lg p-3 shadow-sm">
            <div class="text-sm text-t-secondary">总代理数</div>
            <div class="text-2xl font-bold text-t">{{ store.summaryStats.total }}</div>
          </div>
          <div class="bg-t-surface border rounded-lg p-3 shadow-sm">
            <div class="text-sm text-t-secondary">可用代理</div>
            <div class="text-2xl font-bold text-green-600">{{ store.summaryStats.healthy }}</div>
          </div>
          <div class="bg-t-surface border rounded-lg p-3 shadow-sm">
            <div class="text-sm text-t-secondary">不可用代理</div>
            <div class="text-2xl font-bold text-red-600">{{ store.summaryStats.unhealthy }}</div>
          </div>
          <div class="bg-t-surface border rounded-lg p-3 shadow-sm">
            <div class="text-sm text-t-secondary">平均延迟</div>
            <div class="text-2xl font-bold text-blue-600">{{ formatLatency(store.summaryStats.avgLatency) }}</div>
          </div>
        </div>
        <div v-if="hasPermiOr(['biz:proxy:edit'])" class="bg-t-surface border rounded-lg p-3 shadow-sm flex items-center gap-3 shrink-0">
          <span class="text-sm text-t-secondary">定时健康检查</span>
          <el-switch v-model="store.healthCheckCronEnabled" @change="store.toggleHealthCheckCron" />
          <el-divider direction="vertical" />
          <el-button @click="openTransportDialog">传输配置</el-button>
        </div>
      </div>
    </template>
        <ProxiesTab v-if="loadedTabs.has('proxies')" v-show="activeTab === 'proxies'" />
        <GroupsTab v-if="loadedTabs.has('groups')" v-show="activeTab === 'groups'" />
        <StatsTab v-if="loadedTabs.has('stats')" v-show="activeTab === 'stats'" :active="activeTab === 'stats'" />
        <SwitchLogTab v-if="loadedTabs.has('switch_logs')" v-show="activeTab === 'switch_logs'" />
        <TlsFingerprintTab v-if="loadedTabs.has('tls_fingerprint')" v-show="activeTab === 'tls_fingerprint'" />
    <template #overlay>
      <!-- 全局传输配置弹窗 -->
      <el-dialog v-model="transportDialogVisible" destroy-on-close :show-close="!transportSaving" :close-on-click-modal="false" :close-on-press-escape="!transportSaving" title="全局传输配置" :width="isMobile ? '95%' : '680px'">
        <div class="text-sm text-t-muted mb-3">全局默认值，可在分组和单个代理层级覆盖</div>
        <TransportConfigForm ref="transportEditor" :saving="transportSaving" v-model="transportForm" :inherited="{}" />
        <template #footer>
          <el-button :disabled="transportSaving" @click="transportDialogVisible = false">取消</el-button>
          <el-button type="primary" plain @click="handleSaveTransport(false)" :loading="transportSaving">保存</el-button>
          <el-button type="primary" @click="handleSaveTransport(true)" :loading="transportSaving">保存并且关闭</el-button>
        </template>
      </el-dialog>
    </template>
  </AdminTabPage>
</template>

<script setup>
import { ref, computed, onMounted } from 'vue'
import { ElMessage } from 'element-plus'

import AdminTabPage from './components/admin_tab_page.vue'
import { storage, ProxyPoolKeys } from '@/shared/libs/storage/index.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import useAppStore from '@/admin/store/modules/app.js'
import ProxiesTab from './components/proxies_tab.vue'
import GroupsTab from './components/groups_tab.vue'
import StatsTab from './components/stats_tab.vue'
import SwitchLogTab from './components/switch_log_tab.vue'
import TlsFingerprintTab from './components/tls_fingerprint_tab.vue'
import TransportConfigForm from './components/transport_config_form.vue'
import * as httpApis from './http_api.js'
import { useProxyPoolStore } from './store.js'
import { formatLatency } from './tools.js'

const store = useProxyPoolStore()

const isMobile = computed(() => useAppStore().device === 'mobile')

const navGroups = [
  { key: 'proxy', label: '代理', items: [
    { name: 'proxies', label: '代理列表' },
    { name: 'groups', label: '分组管理' },
    { name: 'tls_fingerprint', label: 'TLS 指纹' },
  ]},
  { key: 'monitor', label: '监控', items: [
    { name: 'stats', label: '统计监控' },
    { name: 'switch_logs', label: '切换日志' },
  ]},
]

const allTabNames = new Set(navGroups.flatMap(g => g.items.map(i => i.name)))
const activeTab = ref('proxies')
const savedTab = storage.get(ProxyPoolKeys.activeTab)
if (savedTab && allTabNames.has(savedTab)) activeTab.value = savedTab

const loadedTabs = ref(new Set([activeTab.value]))

const switchTab = (name) => {
  activeTab.value = name
  loadedTabs.value.add(name)
  storage.set(ProxyPoolKeys.activeTab, name)
}

// 全局传输配置
const transportDialogVisible = ref(false)
const transportForm = ref({})
const transportSaving = ref(false)
const transportEditor = ref(null)

const openTransportDialog = () => {
  transportForm.value = { ...store.transportConfig }
  transportDialogVisible.value = true
}

// closeAfter=true 保存后关弹窗；false 只保存、留在弹窗继续改
const handleSaveTransport = async (closeAfter = true) => {
  if (transportSaving.value) return
  transportSaving.value = true
  try {
    const res = await httpApis.updateTransportConfigApi(transportForm.value)
    if (res?.code !== 200) return
    store.transportConfig = res.data ?? transportForm.value
    transportEditor.value?.markSaved()
    ElMessage.success('保存成功')
    if (closeAfter) transportDialogVisible.value = false
  } finally {
    transportSaving.value = false
  }
}

onMounted(() => {
  store.fetchInit()
})
</script>

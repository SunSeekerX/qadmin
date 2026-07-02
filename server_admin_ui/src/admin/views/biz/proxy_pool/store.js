import { ref, computed } from 'vue'
import { defineStore } from 'pinia'

import * as pagePref from '@/admin/libs/page_pref.js'
import * as httpApis from './http_api.js'

export const useProxyPoolStore = defineStore('proxy_pool', () => {
  // ========== 基础数据 ==========
  const proxies = ref([])
  const groups = ref([])
  const proxyGroupsMap = ref(new Map()) // proxyId → groupId[]
  const healthCheckCronEnabled = ref(true)
  const transportConfig = ref({})
  const initLoading = ref(false)
  const initLoaded = ref(false)
  // 初始化数据(代理/分组/配置)刷新失败标记：失败不清旧值(支撑全页主表/选择器)但显式标记，避免静默伪装成功
  const initRefreshFailed = ref(false)

  const groupsMap = computed(() => new Map(groups.value.map(g => [g.id, g])))
  const summaryStats = computed(() => {
    const list = proxies.value
    const healthy = list.filter(p => p.isHealthy === 1 && p.status === 1).length
    const unhealthy = list.filter(p => p.status === 1 && p.isHealthy !== 1).length
    const disabled = list.filter(p => p.status !== 1).length
    const totalRequests = list.reduce((sum, p) => sum + Number(p.totalRequests ?? 0), 0)
    const successRequests = list.reduce((sum, p) => sum + Number(p.successRequests ?? 0), 0)
    const latencies = list.filter(p => p.avgLatencyMs > 0).map(p => p.avgLatencyMs)
    const avgLatency = latencies.length ? Math.round(latencies.reduce((a, b) => a + b, 0) / latencies.length) : 0
    return { total: list.length, healthy, unhealthy, disabled, totalRequests, successRequests, avgLatency }
  })

  const fetchInit = async (force, silent) => {
    if (initLoading.value) return
    if (initLoaded.value && !force) return
    initLoading.value = true
    const res = await httpApis.getProxyInitApi(silent)
    if (res.code === 200 && res.data) {
      proxies.value = res.data.proxies?.rows ?? []
      groups.value = res.data.groups?.rows ?? []
      // proxyGroups: Record<number, number[]> → Map
      const map = new Map()
      if (res.data.proxyGroups) {
        for (const [k, v] of Object.entries(res.data.proxyGroups)) map.set(Number(k), v)
      }
      proxyGroupsMap.value = map
      healthCheckCronEnabled.value = res.data.healthCheckConfig?.cronEnabled !== false
      transportConfig.value = res.data.transportConfig ?? {}
      initLoaded.value = true
      initRefreshFailed.value = false
    } else {
      // 失败不清旧值(避免后台刷新闪断把全页打白)，但置失败标记供 UI 显式提示"为上次快照"
      initRefreshFailed.value = true
    }
    initLoading.value = false
  }

  const refreshInit = (silent) => fetchInit(true, silent)

  // ========== 操作 loading ==========
  const statsRefreshing = ref(false)

  // ========== 健康检查配置 ==========
  const toggleHealthCheckCron = async (val) => {
    const res = await httpApis.updateHealthCheckConfigApi({ cronEnabled: val })
    if (res.code !== 200) healthCheckCronEnabled.value = !val
  }

  // ========== 本地 patch ==========
  const patchProxy = (id, partial) => {
    const idx = proxies.value.findIndex(p => p.id === id)
    if (idx !== -1) Object.assign(proxies.value[idx], partial)
  }

  const removeProxy = (id) => {
    proxies.value = proxies.value.filter(p => p.id !== id)
    proxyGroupsMap.value.delete(id)
  }

  const removeProxies = (ids) => {
    const idSet = new Set(ids)
    proxies.value = proxies.value.filter(p => !idSet.has(p.id))
    for (const id of ids) proxyGroupsMap.value.delete(id)
  }

  const patchGroup = (id, partial) => {
    const idx = groups.value.findIndex(g => g.id === id)
    if (idx !== -1) Object.assign(groups.value[idx], partial)
  }

  const removeGroup = (id) => {
    groups.value = groups.value.filter(g => g.id !== id)
    // 清理 proxyGroupsMap 中的关联
    for (const [proxyId, gids] of proxyGroupsMap.value) {
      const filtered = gids.filter(gid => gid !== id)
      if (filtered.length) {
        proxyGroupsMap.value.set(proxyId, filtered)
      } else {
        proxyGroupsMap.value.delete(proxyId)
      }
    }
  }

  // ========== ClickHouse 统计 ==========
  const statsTimeRange = ref('1h')
  const dashboardData = ref(null)
  const dashboardLoading = ref(false)
  // 统计服务不可用（ClickHouse 不可用等）：拉取失败时置 true，组件据此显示不可用状态而非伪装空数据
  const dashboardUnavailable = ref(false)
  const switchLogs = ref([])
  const switchLogsTotal = ref(0)
  const switchLogsLoading = ref(false)
  // 切换日志(ClickHouse)不可用：拉取失败置 true，组件据此显示不可用状态而非旧数据/伪装空
  const switchLogsUnavailable = ref(false)
  const switchLogsPage = ref(1)
  const switchLogsPageSize = ref(pagePref.initPageSize('proxy_pool:switch_log', 100))

  const fetchDashboard = async (timeRange, silent) => {
    dashboardLoading.value = true
    const res = await httpApis.getProxyDashboardApi({ timeRange: timeRange || statsTimeRange.value }, silent)
    if (res.code === 200) {
      dashboardData.value = res.data
      dashboardUnavailable.value = false
    } else {
      // 不保留旧数据、不伪装空数据：清空并标记不可用
      dashboardData.value = null
      dashboardUnavailable.value = true
    }
    dashboardLoading.value = false
  }

  const fetchSwitchLogs = async (params = {}) => {
    switchLogsLoading.value = true
    const res = await httpApis.getProxySwitchLogsApi({ pageNum: switchLogsPage.value, pageSize: switchLogsPageSize.value, ...params })
    if (res.code === 200) {
      switchLogs.value = res.data?.rows ?? []
      switchLogsTotal.value = res.data?.total ?? 0
      switchLogsUnavailable.value = false
    } else {
      // 不保留旧数据、不伪装空数据：清空并标记不可用
      switchLogs.value = []
      switchLogsTotal.value = 0
      switchLogsUnavailable.value = true
    }
    switchLogsLoading.value = false
  }

  return {
    // 基础数据
    proxies, groups, proxyGroupsMap, healthCheckCronEnabled, transportConfig,
    groupsMap, summaryStats,
    initLoading, initLoaded, initRefreshFailed, fetchInit, refreshInit,
    // 操作 loading
    statsRefreshing,
    // 健康检查配置
    toggleHealthCheckCron,
    // 本地 patch
    patchProxy, removeProxy, removeProxies,
    patchGroup, removeGroup,
    // ClickHouse 统计
    statsTimeRange, dashboardData, dashboardLoading, dashboardUnavailable, fetchDashboard,
    switchLogs, switchLogsTotal, switchLogsLoading, switchLogsPage, switchLogsPageSize, switchLogsUnavailable, fetchSwitchLogs,
  }
})

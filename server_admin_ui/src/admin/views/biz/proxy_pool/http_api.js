import rawRequest from '@/admin/libs/request.js'

// returnErrorBody: 失败时返回真实错误体 { code, msg, data:null } 而非 null，组件靠 res.code/res.msg 做细粒度处理（如 503 识别 CH 不可用）
// ElMessage 仍由 request.js 全局弹出；需要静默的调用（如轮询）自行传 silent: true
const request = (config) => rawRequest({ returnErrorBody: true, ...config })

// 初始化（silent: 自动刷新轮询时失败不弹 toast）
export const getProxyInitApi = (silent) => request({ url: '/proxy/init', method: 'GET', silent })

// 代理 CRUD
export const getProxiesApi = (params) => request({ url: '/proxy/list', method: 'GET', params })
export const getProxyApi = (id) => request({ url: `/proxy/${id}`, method: 'GET' })
export const createProxyApi = (data) => request({ url: '/proxy', method: 'POST', data })
export const updateProxyApi = (id, data) => request({ url: `/proxy/${id}`, method: 'PUT', data })
export const deleteProxyApi = (id) => request({ url: `/proxy/${id}`, method: 'DELETE' })
export const batchDeleteProxiesApi = (ids) => request({ url: `/proxy/batch/${ids.join(',')}`, method: 'DELETE' })

// 健康检查
export const checkProxyHealthApi = (id) => request({ url: `/proxy/${id}/health-check`, method: 'POST' })
export const checkAllProxiesHealthApi = () => request({ url: '/proxy/health-check/all', method: 'POST' })
export const batchCheckProxyUrlsApi = (urls) => request({ url: '/proxy/batch-check', method: 'POST', data: { urls }, timeout: 120000 })
export const getProxyHealthHistoryApi = (id) => request({ url: `/proxy/${id}/health-history`, method: 'GET' })
export const clearProxyHealthHistoryApi = (id) => request({ url: `/proxy/${id}/health-history`, method: 'DELETE' })
export const checkProxyQualityApi = (id) => request({ url: `/proxy/${id}/quality-check`, method: 'POST', timeout: 60000 })

// 批量创建
export const batchCreateProxiesApi = (items) => request({ url: '/proxy/batch', method: 'POST', data: { items } })

// 分组 CRUD
export const getProxyGroupsApi = () => request({ url: '/proxy/group/list', method: 'GET' })
export const createProxyGroupApi = (data) => request({ url: '/proxy/group', method: 'POST', data })
export const updateProxyGroupApi = (id, data) => request({ url: `/proxy/group/${id}`, method: 'PUT', data })
export const deleteProxyGroupApi = (id) => request({ url: `/proxy/group/${id}`, method: 'DELETE' })

// 代理-分组关联
export const getProxyGroupIdsApi = (id) => request({ url: `/proxy/${id}/groups`, method: 'GET' })
export const getProxiesGroupIdsApi = (proxyIds) => request({ url: '/proxy/groups/batch', method: 'POST', data: { proxyIds } })
export const setProxyGroupsApi = (id, groupIds) => request({ url: `/proxy/${id}/groups`, method: 'PUT', data: { groupIds } })

// 配置
export const getHealthCheckConfigApi = () => request({ url: '/proxy/config/health-check', method: 'GET' })
export const updateHealthCheckConfigApi = (data) => request({ url: '/proxy/config/health-check', method: 'PUT', data })
export const getTransportConfigApi = () => request({ url: '/proxy/config/transport', method: 'GET' })
export const updateTransportConfigApi = (data) => request({ url: '/proxy/config/transport', method: 'PUT', data })

// 路由表状态（silent: 自动刷新轮询时失败不弹 toast，由统计页不可用状态提示）
export const getRouteStatsApi = (silent) => request({ url: '/proxy/route-stats', method: 'GET', silent })

// per-context 统计
export const getProxyContextStatsApi = (id) => request({ url: `/proxy/${id}/context-stats`, method: 'GET' })

// ClickHouse 统计（silent: 自动刷新轮询时失败不弹 toast，由统计页不可用状态提示）
export const getProxyDashboardApi = (params, silent) => request({ url: '/proxy/stats/dashboard', method: 'GET', params, silent })
export const getProxyLatencyTrendApi = (id, params) => request({ url: `/proxy/${id}/latency-trend`, method: 'GET', params })
export const getProxyContextHistoryApi = (id, params) => request({ url: `/proxy/${id}/context-history`, method: 'GET', params })
export const getProxySwitchLogsApi = (params) => request({ url: '/proxy/stats/switch-logs', method: 'GET', params })
// TLS 指纹配置
export const listTlsProfilesApi = () => request({ url: '/proxy/tls-profiles/list', method: 'GET' })
export const getTlsProfileApi = (id) => request({ url: `/proxy/tls-profiles/${id}`, method: 'GET' })
export const createTlsProfileApi = (data) => request({ url: '/proxy/tls-profiles', method: 'POST', data })
export const updateTlsProfileApi = (id, data) => request({ url: `/proxy/tls-profiles/${id}`, method: 'PUT', data })
export const deleteTlsProfileApi = (id) => request({ url: `/proxy/tls-profiles/${id}`, method: 'DELETE' })
export const testTlsProfileApi = (data) => request({ url: '/proxy/tls-profiles/test', method: 'POST', data })

// 压测
export const stressTestStartApi = (data) => request({ url: '/proxy/stress-test', method: 'POST', data })
export const stressTestStopApi = (taskId) => request({ url: `/proxy/stress-test/stop/${taskId}`, method: 'POST' })
export const stressTestTargetsApi = () => request({ url: '/proxy/stress-test/targets', method: 'GET' })
export const stressTestTasksApi = () => request({ url: '/proxy/stress-test/tasks', method: 'GET' })

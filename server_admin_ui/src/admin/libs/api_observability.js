import { service } from '@/admin/libs/request.js'
export const getApiAccessLogsApi = (params) => service({ url: '/monitor/api-access/logs', params })
export const getApiAccessConfigApi = () => service({ url: '/monitor/api-access/config' })
export const updateApiAccessConfigApi = (data) => service({ url: '/monitor/api-access/config', method: 'PUT', data })
export const deleteApiAccessLogsApi = (records) => service({ url: '/monitor/api-access/logs/batch-delete', method: 'POST', data: { records } })
export const clearApiAccessLogsApi = () => service({ url: '/monitor/api-access/logs', method: 'DELETE' })
export const getObservabilityErrorsApi = (params) => service({ url: '/monitor/errors/logs', params })
export const deleteObservabilityErrorsApi = (records) => service({ url: '/monitor/errors/logs/batch-delete', method: 'POST', data: { records } })
export const clearObservabilityErrorsApi = () => service({ url: '/monitor/errors/logs', method: 'DELETE' })

import request from '@/admin/libs/request.js'

const base = '/monitor/frontend'
export const getFrontendConfig = () => request({ url: `${base}/config`, method: 'GET' })
export const saveFrontendConfig = (data) => request({ url: `${base}/config`, method: 'PUT', data })
export const getFrontendSummary = (params) => request({ url: `${base}/summary`, method: 'GET', params })
export const getFrontendEvents = (params) => request({ url: `${base}/events`, method: 'GET', params })
export const getFrontendAlerts = (params) => request({ url: `${base}/alerts`, method: 'GET', params })

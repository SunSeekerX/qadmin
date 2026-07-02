import request from '@/admin/libs/request.js'

export const listIsayApi = (params) => request({ url: '/isay/list', method: 'GET', params })
export const getIsayApi = (id) => request({ url: `/isay/${id}`, method: 'GET' })
export const addIsayApi = (data) => request({ url: '/isay', method: 'POST', data })
export const updateIsayApi = (data) => request({ url: '/isay', method: 'PUT', data })
export const deleteIsayApi = (id) => request({ url: `/isay/${id}`, method: 'DELETE' })

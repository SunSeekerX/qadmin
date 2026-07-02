// src/views/biz/nav/http_api.js — 导航业务接口（就地，对齐 llysc 业务模块风格）
import request from '@/admin/libs/request.js'

// 分类
export const listNavCategory = (params) => request({ url: '/nav/categories', method: 'GET', params })
export const addNavCategory = (data) => request({ url: '/nav/categories', method: 'POST', data })
export const getNavCategory = (id) => request({ url: `/nav/categories/${id}`, method: 'GET' })
export const updateNavCategory = (id, data) => request({ url: `/nav/categories/${id}`, method: 'PUT', data })
export const delNavCategory = (data) => request({ url: '/nav/categories', method: 'DELETE', data })

// 网站
export const listNavCategoryWebsites = (categoryId, params) =>
  request({ url: `/nav/categories/${categoryId}/websites/paging`, method: 'GET', params })
export const addWebsite = (data) => request({ url: '/nav/websites', method: 'POST', data })
export const getWebsite = (id) => request({ url: `/nav/websites/${id}`, method: 'GET' })
export const updateWebsite = (id, data) => request({ url: `/nav/websites/${id}`, method: 'PUT', data })
export const delWebsite = (data) => request({ url: '/nav/websites', method: 'DELETE', data })

import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, dataObj, ok } from '@/lib/schemas'

export default defineContract({
  module: 'base.monitor',
  endpoints: [
    {
      id: 'server_info',
      method: 'GET',
      path: '/monitor/dashboard',
      description: '服务器监控信息（CPU/内存/磁盘）；原 /monitor/server 已并入 /monitor/dashboard',
      auth: 'admin',
      response: { status: 200, schema: dataObj() },
    },
    {
      id: 'cache_info',
      method: 'GET',
      path: '/monitor/cache',
      description: 'Redis 缓存监控信息',
      auth: 'admin',
      response: { status: 200, schema: ok() },
    },
    {
      id: 'online_list',
      method: 'GET',
      path: '/monitor/online/list',
      description: '在线用户列表',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged() },
    },
    {
      id: 'operlog_list',
      method: 'GET',
      path: '/monitor/operlog/list',
      description: '操作日志列表',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged() },
    },
    {
      id: 'logininfor_list',
      method: 'GET',
      path: '/monitor/logininfor/list',
      description: '登录日志列表',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged() },
    },
    {
      id: 'job_list',
      method: 'GET',
      path: '/monitor/job/list',
      description: '定时任务列表',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged() },
    },
  ],
})

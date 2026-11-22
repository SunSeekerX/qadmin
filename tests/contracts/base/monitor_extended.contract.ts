import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, dataObj, ok, unauthorized } from '@/lib/schemas'

// monitor 扩展：dashboard/resource/database/diagnostics 的只读监控端点 + jobLog 查询
// 破坏性操作（清缓存/清日志/强退/重置 diag-key）放 lifecycle 真实执行，见 monitor_destructive.lifecycle.ts
// raw 端点（getNames/database.tables 用 @Keep 原样返回数组）用宽松 schema
const rawArrayish = z.union([z.array(z.any()), z.record(z.string(), z.any())])

export default defineContract({
  module: 'monitor.extended',
  endpoints: [
    {
      id: 'dashboard',
      method: 'GET',
      path: '/monitor/dashboard',
      description: '监控仪表盘（server/db/redis 聚合）',
      auth: 'admin',
      response: { status: 200, schema: dataObj() },
    },
    {
      id: 'cache_names',
      method: 'GET',
      path: '/monitor/cache/getNames',
      description: '缓存分类名列表',
      auth: 'admin',
      response: { status: 200, schema: rawArrayish },
    },
    {
      id: 'resource_table_sizes',
      method: 'GET',
      path: '/monitor/resource/table-sizes',
      description: '表空间占用',
      auth: 'admin',
      response: { status: 200, schema: ok() },
    },
    {
      id: 'resource_redis_memory',
      method: 'GET',
      path: '/monitor/resource/redis-memory',
      description: 'Redis 内存快照',
      auth: 'admin',
      response: { status: 200, schema: ok() },
    },
    {
      id: 'resource_redis_history',
      method: 'GET',
      path: '/monitor/resource/redis-memory/history',
      description: 'Redis 内存历史',
      auth: 'admin',
      response: { status: 200, schema: ok() },
    },
    {
      id: 'db_tables',
      method: 'GET',
      path: '/monitor/database/tables',
      description: '数据库表清单（admin 角色）',
      auth: 'admin',
      response: { status: 200, schema: rawArrayish },
    },
    {
      id: 'db_columns',
      method: 'GET',
      path: '/monitor/database/columns/config',
      description: 'config 表字段（admin 角色）',
      auth: 'admin',
      response: { status: 200, schema: rawArrayish },
    },
    {
      id: 'diagnostics_diag_key',
      method: 'GET',
      path: '/monitor/diagnostics/diag-key',
      description: '诊断密钥查询（admin 角色）',
      auth: 'admin',
      response: { status: 200, schema: ok() },
    },
    {
      id: 'joblog_list',
      method: 'GET',
      path: '/monitor/jobLog/list',
      description: '任务日志分页',
      auth: 'admin',
      request: { query: { pageNum: 1, pageSize: 10 } },
      response: { status: 200, schema: paged() },
    },

    // ---- 负向 ----
    {
      id: 'dashboard_no_token',
      method: 'GET',
      path: '/monitor/dashboard',
      description: '无 token 查询仪表盘应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      response: { status: 200, schema: unauthorized() },
    },
  ],
})

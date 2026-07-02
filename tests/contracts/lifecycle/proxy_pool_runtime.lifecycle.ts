import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'
import { ensureLocalProxyEnv } from '@/lib/local_proxy_env'

const PROXY_NAME = `${TEST_PREFIX}proxy`
const GROUP_NAME = `${TEST_PREFIX}proxy_runtime_group`

export default defineLifecycle({
  module: 'biz.proxy_pool.runtime',
  steps: [
    {
      id: 'boot_local_proxy_env',
      description: '启动本地 socks5 与目标服务',
      method: 'GET',
      path: '/proxy/stress-test/targets',
      response: { schema: z.object({ code: z.literal(200), data: z.array(z.any()) }).passthrough() },
      after: async (_data, ctx) => {
        const env = await ensureLocalProxyEnv()
        ctx.vars.localTargetUrl = `http://127.0.0.1:${env.targetPort}/health`
        ctx.vars.localTargetJsonUrl = `http://127.0.0.1:${env.targetPort}/ip`
        ctx.vars.localProxyUrl = `socks5://127.0.0.1:${env.socksPort}`
      },
    },
    {
      id: 'create_proxy_group',
      description: '创建运行态测试分组',
      method: 'POST',
      path: '/proxy/group',
      body: { name: GROUP_NAME, description: 'runtime group', status: 1, sort: 1 },
      response: { schema: z.object({ code: z.literal(200), data: z.object({ id: z.number(), message: z.string() }).passthrough() }).passthrough() },
      after: (data, ctx) => { ctx.vars.groupId = data.id },
    },
    {
      id: 'create_proxy',
      description: '创建本地 socks5 代理',
      method: 'POST',
      path: '/proxy',
      body: (ctx) => ({ name: PROXY_NAME, url: ctx.vars.localProxyUrl, status: 1, baseWeight: 30, tier: 3 }),
      response: { schema: z.object({ code: z.literal(200), data: z.object({ id: z.number(), message: z.string() }).passthrough() }).passthrough() },
      after: (data, ctx) => { ctx.vars.proxyId = data.id },
    },
    {
      id: 'get_proxy',
      description: '读取代理详情',
      method: 'GET',
      path: (ctx) => `/proxy/${ctx.vars.proxyId}`,
      response: { schema: z.any() },
    },
    {
      id: 'update_proxy',
      description: '更新代理备注和状态',
      method: 'PUT',
      path: (ctx) => `/proxy/${ctx.vars.proxyId}`,
      body: { remark: 'updated by test', status: 1, baseWeight: 40 },
      response: { schema: z.object({ code: z.literal(200), data: z.object({ message: z.string() }).passthrough() }).passthrough() },
    },
    {
      id: 'set_proxy_groups',
      description: '给代理绑定测试分组',
      method: 'PUT',
      path: (ctx) => `/proxy/${ctx.vars.proxyId}/groups`,
      body: (ctx) => ({ groupIds: [ctx.vars.groupId] }),
      response: { schema: z.object({ code: z.literal(200), data: z.object({ message: z.string() }).passthrough() }).passthrough() },
    },
    {
      id: 'get_proxy_groups',
      description: '读取代理分组',
      method: 'GET',
      path: (ctx) => `/proxy/${ctx.vars.proxyId}/groups`,
      response: { schema: z.array(z.number()).or(z.object({ code: z.literal(200), data: z.array(z.number()) }).passthrough()) },
    },
    {
      id: 'get_proxies_groups_batch',
      description: '批量读取代理分组',
      method: 'POST',
      path: '/proxy/groups/batch',
      body: (ctx) => ({ proxyIds: [ctx.vars.proxyId] }),
      response: { schema: z.object({ code: z.literal(200), data: z.record(z.string(), z.array(z.number())) }).passthrough() },
    },
    {
      id: 'health_check_single',
      description: '单代理健康检查',
      method: 'POST',
      path: (ctx) => `/proxy/${ctx.vars.proxyId}/health-check`,
      response: { schema: z.object({ code: z.literal(200), data: z.object({ healthy: z.boolean(), latencyMs: z.number() }).passthrough() }).passthrough() },
    },
    {
      id: 'health_history_list',
      description: '读取健康检查历史',
      method: 'GET',
      path: (ctx) => `/proxy/${ctx.vars.proxyId}/health-history`,
      response: { schema: z.object({ code: z.literal(200), data: z.array(z.any()) }).passthrough() },
    },
    {
      id: 'clear_health_history',
      description: '清空健康检查历史',
      method: 'DELETE',
      path: (ctx) => `/proxy/${ctx.vars.proxyId}/health-history`,
      response: { schema: z.object({ code: z.literal(200), data: z.object({ message: z.string() }).passthrough() }).passthrough() },
    },
    {
      id: 'quality_check_single',
      description: '单代理质量检测',
      method: 'POST',
      path: (ctx) => `/proxy/${ctx.vars.proxyId}/quality-check`,
      response: { schema: z.any() },
    },
    {
      id: 'context_stats',
      description: '读取代理上下文统计',
      method: 'GET',
      path: (ctx) => `/proxy/${ctx.vars.proxyId}/context-stats`,
      response: { schema: z.object({ code: z.literal(200), data: z.object({ workerId: z.string(), stats: z.array(z.any()) }).passthrough() }).passthrough() },
    },
    {
      id: 'context_history',
      description: '读取代理上下文历史',
      method: 'GET',
      path: (ctx) => `/proxy/${ctx.vars.proxyId}/context-history`,
      query: { timeRange: '1h' },
      response: { schema: z.object({ code: z.literal(200), data: z.array(z.any()) }).passthrough() },
    },
    {
      id: 'latency_trend',
      description: '读取代理延迟趋势',
      method: 'GET',
      path: (ctx) => `/proxy/${ctx.vars.proxyId}/latency-trend`,
      query: { timeRange: '1h' },
      response: { schema: z.object({ code: z.literal(200), data: z.array(z.any()) }).passthrough() },
    },
    {
      id: 'stress_test_start',
      description: '启动压测任务',
      method: 'POST',
      path: '/proxy/stress-test',
      body: (ctx) => ({
        proxyId: ctx.vars.proxyId,
        targetUrl: ctx.vars.localTargetUrl,
        method: 'GET',
        mode: 'count',
        concurrency: 1,
        totalCount: 1,
        durationSec: 1,
        timeoutSec: 2,
        steps: [],
        stepSeconds: 1,
        bandwidthUrl: ctx.vars.localTargetUrl,
        bandwidthSamples: 1,
        errorThreshold: 100,
        latencyThreshold: 5000,
        socksSamples: 1,
        keepAliveSec: 1,
      }),
      response: { schema: z.object({ code: z.literal(200), data: z.object({ taskId: z.string(), ticket: z.string() }).passthrough() }).passthrough() },
      after: (data, ctx) => { ctx.vars.taskId = data.taskId },
    },
    {
      id: 'stress_test_stop',
      description: '停止压测任务',
      method: 'POST',
      path: (ctx) => `/proxy/stress-test/stop/${ctx.vars.taskId}`,
      response: { schema: z.object({ code: z.literal(200), data: z.object({ message: z.string() }).passthrough() }).passthrough() },
    },
    {
      id: 'batch_create_validation',
      description: '批量创建代理（含 1 条本地代理）',
      method: 'POST',
      path: '/proxy/batch',
      body: (ctx) => ({ items: [{ name: `${PROXY_NAME}_batch`, url: ctx.vars.localProxyUrl }] }),
      response: { schema: z.object({ code: z.literal(200), data: z.object({ created: z.number(), failed: z.number(), createdIds: z.array(z.number()) }).passthrough() }).passthrough() },
      after: (data, ctx) => { ctx.vars.batchProxyIds = data.createdIds },
    },
    {
      id: 'batch_delete',
      description: '批量删除创建出来的代理',
      method: 'DELETE',
      path: (ctx) => `/proxy/batch/${(ctx.vars.batchProxyIds || []).join(',')}`,
      response: { schema: z.object({ code: z.literal(200), data: z.object({ message: z.string() }).passthrough() }).passthrough() },
    },
    {
      id: 'delete_proxy',
      description: '删除测试代理',
      method: 'DELETE',
      path: (ctx) => `/proxy/${ctx.vars.proxyId}`,
      response: { schema: z.object({ code: z.literal(200), data: z.object({ message: z.string() }).passthrough() }).passthrough() },
    },
    {
      id: 'delete_proxy_group',
      description: '删除测试分组',
      method: 'DELETE',
      path: (ctx) => `/proxy/group/${ctx.vars.groupId}`,
      response: { schema: z.object({ code: z.literal(200), data: z.object({ message: z.string() }).passthrough() }).passthrough() },
    },
  ],
})

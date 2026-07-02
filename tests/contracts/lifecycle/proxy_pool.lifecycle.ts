import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

const GROUP_NAME = `${TEST_PREFIX}proxy_group`
const TLS_NAME = `${TEST_PREFIX}tls_profile`

export default defineLifecycle({
  module: 'biz.proxy_pool',
  steps: [
    {
      id: 'create_group',
      description: '创建代理分组',
      method: 'POST',
      path: '/proxy/group',
      body: { name: GROUP_NAME, description: 'qa group', status: 1, sort: 1 },
      response: { schema: z.object({ code: z.literal(200), data: z.object({ id: z.number(), message: z.string() }).passthrough() }).passthrough() },
      after: (data, ctx) => { ctx.vars.groupId = data.id },
    },
    {
      id: 'update_group',
      description: '更新代理分组',
      method: 'PUT',
      path: (ctx) => `/proxy/group/${ctx.vars.groupId}`,
      body: { name: `${GROUP_NAME}_updated`, description: 'qa group updated', status: 0, sort: 2 },
      response: { schema: z.object({ code: z.literal(200), data: z.object({ message: z.string() }).passthrough() }).passthrough() },
    },
    {
      id: 'update_health_config',
      description: '更新健康检查配置',
      method: 'PUT',
      path: '/proxy/config/health-check',
      body: { cronEnabled: false },
      response: { schema: z.object({ code: z.literal(200), data: z.object({ cronEnabled: z.boolean() }).passthrough() }).passthrough() },
    },
    {
      id: 'verify_health_config',
      description: '确认健康检查配置生效',
      method: 'GET',
      path: '/proxy/config/health-check',
      response: { schema: z.object({ code: z.literal(200), data: z.object({ cronEnabled: z.boolean() }).passthrough() }).passthrough() },
      after: (data) => {
        if (data.cronEnabled !== false) throw new Error(`健康检查配置未更新: ${JSON.stringify(data)}`)
      },
    },
    {
      id: 'update_transport_config',
      description: '更新全局传输层配置',
      method: 'PUT',
      path: '/proxy/config/transport',
      body: { tcpNoDelay: true, allowH2: false, socksTimeout: 1234 },
      response: { schema: z.any() },
    },
    {
      id: 'verify_transport_config',
      description: '确认全局传输层配置生效',
      method: 'GET',
      path: '/proxy/config/transport',
      response: { schema: z.any() },
      after: (data) => {
        if (data.tcpNoDelay !== true || data.allowH2 !== false || data.socksTimeout !== 1234) {
          throw new Error(`传输层配置未生效: ${JSON.stringify(data)}`)
        }
      },
    },
    {
      id: 'create_tls_profile',
      description: '创建 TLS 指纹配置',
      method: 'POST',
      path: '/proxy/tls-profiles',
      body: { name: TLS_NAME, description: 'qa tls', alpnProtocols: ['http/1.1'], minVersion: 'TLSv1.2', maxVersion: 'TLSv1.3' },
      response: { schema: z.object({ code: z.literal(200), data: z.object({ id: z.number(), message: z.string() }).passthrough() }).passthrough() },
      after: (data, ctx) => { ctx.vars.tlsId = data.id },
    },
    {
      id: 'update_tls_profile',
      description: '更新 TLS 指纹配置',
      method: 'PUT',
      path: (ctx) => `/proxy/tls-profiles/${ctx.vars.tlsId}`,
      body: { name: `${TLS_NAME}_updated`, description: 'qa tls updated', status: 0, sort: 9, alpnProtocols: ['h2', 'http/1.1'], minVersion: 'TLSv1.2', maxVersion: 'TLSv1.3' },
      response: { schema: z.object({ code: z.literal(200), data: z.object({ message: z.string() }).passthrough() }).passthrough() },
    },
    {
      id: 'get_tls_profile',
      description: '读取 TLS 指纹配置详情',
      method: 'GET',
      path: (ctx) => `/proxy/tls-profiles/${ctx.vars.tlsId}`,
      response: { schema: z.any() },
    },
    {
      id: 'test_tls_profile_localhost',
      description: '测试 TLS 指纹配置到本地端口，返回错误也算接口可用',
      method: 'POST',
      path: '/proxy/tls-profiles/test',
      body: (ctx) => ({ host: '127.0.0.1', port: 65535, profileId: ctx.vars.tlsId }),
      response: { schema: z.object({ code: z.literal(200), data: z.object({ protocol: z.string(), cipher: z.string(), authorized: z.boolean() }).passthrough() }).passthrough() },
    },
    {
      id: 'delete_tls_profile',
      description: '删除 TLS 指纹配置',
      method: 'DELETE',
      path: (ctx) => `/proxy/tls-profiles/${ctx.vars.tlsId}`,
      response: { schema: z.object({ code: z.literal(200), data: z.object({ message: z.string() }).passthrough() }).passthrough() },
    },
    {
      id: 'verify_tls_profile_deleted',
      description: '确认 TLS 指纹配置已删除',
      method: 'GET',
      path: '/proxy/tls-profiles/list',
      response: { schema: z.object({ code: z.literal(200), data: z.object({ rows: z.array(z.any()) }).passthrough() }).passthrough() },
      after: (data, ctx) => {
        if ((data.rows as any[]).some((item) => Number(item.id) === Number(ctx.vars.tlsId))) {
          throw new Error(`TLS 指纹配置未删除: ${ctx.vars.tlsId}`)
        }
      },
    },
    {
      id: 'delete_group',
      description: '删除代理分组',
      method: 'DELETE',
      path: (ctx) => `/proxy/group/${ctx.vars.groupId}`,
      response: { schema: z.object({ code: z.literal(200), data: z.object({ message: z.string() }).passthrough() }).passthrough() },
    },
    {
      id: 'verify_group_deleted',
      description: '确认代理分组已删除',
      method: 'GET',
      path: '/proxy/group/list',
      response: { schema: z.object({ code: z.literal(200), data: z.object({ rows: z.array(z.any()) }).passthrough() }).passthrough() },
      after: (data, ctx) => {
        if ((data.rows as any[]).some((item) => Number(item.id) === Number(ctx.vars.groupId))) {
          throw new Error(`代理分组未删除: ${ctx.vars.groupId}`)
        }
      },
    },
    {
      id: 'health_check_all',
      description: '触发全量健康检查',
      method: 'POST',
      path: '/proxy/health-check/all',
      response: { schema: z.object({ code: z.literal(200), data: z.object({ started: z.boolean(), message: z.string() }).passthrough() }).passthrough() },
    },
    {
      id: 'stress_test_tasks',
      description: '读取压测任务列表',
      method: 'GET',
      path: '/proxy/stress-test/tasks',
      response: { schema: z.object({ code: z.literal(200), data: z.array(z.any()) }).passthrough() },
    },
    {
      id: 'stress_test_targets',
      description: '读取压测预设目标',
      method: 'GET',
      path: '/proxy/stress-test/targets',
      response: { schema: z.object({ code: z.literal(200), data: z.array(z.any()) }).passthrough() },
    },
    {
      id: 'stress_test_validation',
      description: '启动压测缺 proxyId 应业务失败',
      method: 'POST',
      path: '/proxy/stress-test',
      body: { targetUrl: 'https://example.com', method: 'GET', mode: 'count', concurrency: 1, totalCount: 1, durationSec: 1, timeoutSec: 1, steps: [], stepSeconds: 1, bandwidthUrl: '', bandwidthSamples: 1, errorThreshold: 0, latencyThreshold: 0, socksSamples: 1, keepAliveSec: 1 },
      expect: 'bizError',
      response: { schema: z.object({ code: z.number().refine((v) => v !== 200), msg: z.string() }).passthrough() },
    },
    {
      id: 'batch_check_empty',
      description: '批量检查空 URL 列表',
      method: 'POST',
      path: '/proxy/batch-check',
      body: { urls: [] },
      response: { schema: z.object({ code: z.literal(200), data: z.object({ results: z.array(z.any()), truncated: z.boolean(), total: z.number(), checked: z.number() }).passthrough() }).passthrough() },
    },
  ],
})

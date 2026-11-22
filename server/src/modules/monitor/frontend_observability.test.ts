import assert from 'node:assert/strict'
import { test } from 'node:test'
import { readFileSync } from 'node:fs'
import { resolve } from 'node:path'
import { plainToInstance } from 'class-transformer'
import { validateSync } from 'class-validator'
import { Reflector } from '@nestjs/core'
import { Test } from '@nestjs/testing'
import { ValidationPipe } from '@nestjs/common'
import { NestExpressApplication } from '@nestjs/platform-express'
import * as express from 'express'
import { request as httpRequest } from 'node:http'
import { PlatformAdminGuard } from 'src/modules/system/sys_tenant_platform_admin.guard'
import { RolePermissionAuthGuard } from 'src/common/guards'
import * as constants from 'src/common/constants'

import * as rules from './frontend_observability_rules'
import { FrontendObservabilityService, frontendHistogramQuantile } from './frontend_observability.service'
import { MonFrontendQueryDto } from './monitor.dto'
import { FrontendObservabilityController, frontendTelemetryBodyParser, frontendTelemetryCors } from './frontend_observability.controller'

const now = 1793620800000
const input = () => ({ project: 'qadmin', app: 'admin', environment: 'production', release: 'test', sessionId: 'session-1', events: [{ id: 'event-1', occurredAt: now, updatedAt: now, metric: 'INP', value: 300, sampleClass: 'baseline', sampleRate: 1, route: '/admin/test', action: 'search', device: 'desktop', browser: 'chrome' }] })

test('frontend telemetry validates sampling, timestamps, metadata, ids and body bounds', () => {
  assert.equal(rules.validateFrontendBatch(input(), now).events[0].pageSize, 0)
  for (const patch of [{ sampleRate: 0 }, { value: NaN }, { updatedAt: now - 1 }, { occurredAt: now + 60001 }, { occurredAt: now - 30 * 86400000 }, { route: '/admin/test?token=secret' }, { metric: 'FID' }, { attribution: { nested: {} } }, { device: ['desktop'] }, { sampleClass: ['baseline'] }]) {
    const row = input(); Object.assign(row.events[0], patch)
    assert.throws(() => rules.validateFrontendBatch(row, now))
  }
  const duplicate = input(); duplicate.events.push({ ...duplicate.events[0] })
  assert.throws(() => rules.validateFrontendBatch(duplicate, now), /重复/)
  assert.throws(() => rules.validateFrontendBatch({ ...input(), unused: 'a'.repeat(65536) }, now), /64 KiB/)
})

test('project registration defaults to exact same origin and supports explicit origins only', () => {
  const config = rules.defaultFrontendConfig()
  assert.equal(rules.frontendOriginAllowed(config, 'qadmin', 'https://example.com', 'https://example.com'), true)
  assert.equal(rules.frontendOriginAllowed(config, 'qadmin', '', 'https://example.com'), false)
  assert.equal(rules.frontendOriginAllowed(config, 'other', 'https://example.com', 'https://example.com'), false)
  assert.equal(rules.frontendOriginAllowed(config, 'qadmin', 'https://evil.com', 'https://example.com'), false)
  config.projects[0].origins = ['https://other.example']
  assert.equal(rules.frontendOriginAllowed(config, 'qadmin', 'https://other.example', 'https://example.com'), true)
  assert.throws(() => rules.validateFrontendConfig({ ...config, projects: [config.projects[0], config.projects[0]] }), /重复/)
  assert.throws(() => rules.frontendOrigin('https://example.com/path'))
})

test('histogram quantile merges count populations rather than averaging individual percentiles', () => {
  const bucket = (value: number) => 1 + Math.floor(Math.log1p(value) / Math.log(1.01))
  const value = frontendHistogramQuantile([[bucket(10), 95], [bucket(1000), 5]], 0.95, 1000, 'INP')
  assert.ok(value >= 10 && value <= 10.55)
  assert.equal(frontendHistogramQuantile([[0, 20]], 0.75, 0, 'CLS'), 0)
})

test('shared Go/Nest histogram contract covers CLS, population weights and tail values', () => {
  const fixture = JSON.parse(readFileSync(resolve(__dirname, '../../../../tests/fixtures/frontend_observability/histogram.json'), 'utf8'))
  for (const row of fixture.cases) {
    const scale = row.metric === 'CLS' ? 1000 : 1
    const histogram: [number, number][] = row.values.map(entry => [entry.value === 0 ? 0 : 1 + Math.floor(Math.log1p(entry.value * scale) / Math.log(1.01)), entry.count])
    const actual = frontendHistogramQuantile(histogram, row.fraction, Math.max(...row.values.map(entry => entry.value)), row.metric)
    assert.ok(actual >= row.min && actual <= row.max, row.name + ': ' + actual)
  }
})

test('query validates sorting, metric enum and bounded page counts', () => {
  assert.equal(validateSync(plainToInstance(MonFrontendQueryDto, { hours: '24', page: '1', limit: '100' })).length, 0)
  for (const query of [{ sort: 'payload' }, { metric: 'evil' }, { hours: '4321' }, { limit: '1001' }, { page: '10001' }]) assert.ok(validateSync(plainToInstance(MonFrontendQueryDto, query)).length)
})

test('raw confirmed insert precedes dirty marker and failed storage never acknowledges', async () => {
  const calls: string[] = []
  const service = new FrontendObservabilityService(null, { eval: async () => { calls.push('dirty') } } as never, { insert: async () => { calls.push('insert') } } as never, null)
  service.getConfig = async () => rules.defaultFrontendConfig()
  const batch = input(); batch.events[0].occurredAt = Date.now(); batch.events[0].updatedAt = Date.now()
  assert.deepEqual(await service.ingest(batch, 'https://example.com', 'https://example.com'), { accepted: 1 })
  assert.deepEqual(calls, ['insert', 'dirty'])
})

test('raw query uses FINAL and explicit order before server-side pagination', async () => {
  const sql: string[] = []
  const service = new FrontendObservabilityService(null, null, { query: async query => { sql.push(query); return query.includes('count() AS total') ? [{ total: '0' }] : [] } } as never, null)
  await service.events(plainToInstance(MonFrontendQueryDto, { sort: 'value', order: 'asc', sampleClass: 'baseline' }))
  assert.match(sql[0], /FINAL WHERE/)
  assert.match(sql[0], /sample_class=\{sampleClass:String\}/)
  assert.match(sql[0], /ORDER BY value ASC,occurred_at ASC,id ASC,project,app,environment LIMIT/)
  await assert.rejects(service.events(plainToInstance(MonFrontendQueryDto, { hours: 721 })), /30 天/)
})

test('registered collector preflight is narrow and never enables administrator API CORS', async () => {
  const service = { getConfig: async () => rules.defaultFrontendConfig() } as FrontendObservabilityService
  const middleware = frontendTelemetryCors(service, '/api')
  const invoke = async (path: string, origin: string, method = 'OPTIONS') => {
    const result = { status: 0, headers: {} as Record<string, string>, next: false }
    await new Promise<void>((resolve, reject) => {
      const response = {
        setHeader(name, value) { result.headers[name] = value }, vary() {},
        status(status) { result.status = status; return this }, json() { resolve() }, end() { resolve() },
      }
      middleware({ path, method, protocol: 'https', get: name => name === 'origin' ? origin : 'example.com' } as never, response as never, error => { result.next = true; if (error) reject(error); else resolve() })
    })
    return result
  }
  const accepted = await invoke('/api-nest/monitor/frontend/events', 'https://example.com')
  assert.equal(accepted.status, 204)
  assert.equal(accepted.headers['Access-Control-Allow-Origin'], 'https://example.com')
  assert.equal((await invoke('/api/monitor/frontend/events', 'https://evil.example')).status, 403)
  assert.equal((await invoke('/api/monitor/frontend/events', '')).status, 403)
  assert.equal((await invoke('/api/monitor/frontend/config', 'https://example.com')).next, true)
})

test('hourly summary reads committed versions with FINAL and never averages percentiles', async () => {
  const calls: string[] = []
  const service = new FrontendObservabilityService(null, { zcard: async () => 2, hgetall: async () => ({}) } as never, { query: async query => { calls.push(query); return query.includes('count() AS total') ? [{ total: 0 }] : [] } } as never, null)
  service.getConfig = async () => ({ ...rules.defaultFrontendConfig(), alerts: { ...rules.defaultFrontendConfig().alerts, enabled: false } })
  const result = await service.summary(plainToInstance(MonFrontendQueryDto, {}))
  assert.equal(result.capabilities.pendingHours, 2)
  assert.equal(result.capabilities.aggregationLagSeconds, null)
  assert.match(calls[0], /mon_frontend_hourly AS h FINAL/)
  assert.match(calls[0], /mon_frontend_hour_commit FINAL/)
  assert.match(calls[0], /sumMap\(buckets,counts\)/)
  assert.match(calls[0], /h.revision=c.revision/)
  assert.doesNotMatch(calls[0], /avg\(p/)
})

test('an incomplete hourly write leaves dirty marker and cannot publish a commit', async () => {
  const writes: string[] = [], evals: string[] = []
  const hour = String(Math.floor(Date.now() / 3600000) * 3600)
  const service = new FrontendObservabilityService(null, { zrange: async key => key.endsWith(':dirty') ? [hour, '12'] : [], hkeys: async () => [], hset: async () => {}, zadd: async () => {}, expire: async () => {}, eval: async script => { evals.push(script) } } as never,
    { query: async () => [{ project: 'qadmin', app: 'admin', environment: 'production', release: 'test', route: '/test', action: 'search', metric: 'INP', device: 'desktop', browser: 'chrome', bucket: 30, n: 1, maximum: 5 }], insert: async table => { writes.push(table); throw new Error('CH fixture write failure') } } as never, null)
  await assert.rejects(service.rebuildHour(), /CH fixture write failure/)
  assert.deepEqual(writes, ['mon_frontend_hourly'])
  assert.deepEqual(evals, [])
})

test('HTTP business/body failure phase counts as failure without replacing the wire status', async () => {
  const queries: string[] = [], writes: Array<{ table: string; rows: any[] }> = []
  const service = new FrontendObservabilityService(null, { eval: async () => 1 } as never, {
    query: async sql => { queries.push(sql); return [{ project: 'qadmin', app: 'admin', environment: 'production', release: 'test', route: '/test', action: 'http', metric: 'http', device: 'desktop', browser: 'Chrome', page_size: 100, bucket: 1, n: 2, failures: 1, maximum: 10 }] },
    insert: async (table, rows) => { writes.push({ table, rows }) },
  } as never, null)
  await (service as any).rebuildSelectedHour(Math.floor(Date.now() / 3600000) * 3600, Date.now())
  assert.match(queries[0], /status=0 OR status>=400 OR JSONExtractString\(payload,'attribution','phase'\)='error'/)
  assert.equal(writes[0].rows[0].error_count, 1)
  assert.equal(writes[0].rows[0].count, 2)
  assert.deepEqual(writes.map(row => row.table), ['mon_frontend_hourly', 'mon_frontend_hour_commit'])
})

test('platform monitoring is inaccessible to tenant admins even with wildcard permission', async () => {
  const reflector = new Reflector()
  const platform = new PlatformAdminGuard(reflector)
  const roles = new RolePermissionAuthGuard(reflector, { get: async () => JSON.stringify(['*:*:*']) } as never)
  const context = (method: keyof FrontendObservabilityController, tenantId: number | undefined) => ({
    getClass: () => FrontendObservabilityController,
    getHandler: () => FrontendObservabilityController.prototype[method],
    switchToHttp: () => ({ getRequest: () => ({ user: { userId: 10, tenantId } }) }),
  }) as never
  for (const method of ['config', 'saveConfig', 'summary', 'events', 'alerts'] as const) {
    assert.equal(await roles.canActivate(context(method, 9)), true)
    assert.throws(() => platform.canActivate(context(method, 9)), /仅平台/)
    assert.throws(() => platform.canActivate(context(method, undefined)), /仅平台/)
    assert.equal(platform.canActivate(context(method, 0)), true)
  }
  assert.equal(platform.canActivate(context('ingest', undefined)), true)
  assert.equal(reflector.get(constants.TENANT_IGNORE_KEY, FrontendObservabilityController), true)
})

test('alert persistence completes before dedup and healthy unobserved issue does not create noise', async () => {
  const calls: string[] = [], states = new Map<string, string>(), rows = new Map<string, unknown>()
  let failWrite = false
  const clean = { select() { return this }, where() { return this }, orderBy() { return this }, addOrderBy() { return this }, take() { return this }, async getMany() { return [] } }
  const records = {
    findOneBy: async ({ id }) => rows.get(id),
    upsert: async row => { calls.push('persist'); if (failWrite) throw new Error('write failed'); rows.set(row.id, row) },
    createQueryBuilder: () => clean,
  }
  const redis = { get: async key => key.endsWith(':revision') ? '1' : null, hgetall: async () => Object.fromEntries(states), hset: async (_key, id, state) => { calls.push('dedup'); states.set(id, state) }, expire: async () => 1, eval: async () => 1 }
  const service = new FrontendObservabilityService(null, redis as never, null, records as never)
  service.getConfig = async () => rules.defaultFrontendConfig()
  const row = { project: 'qadmin', app: 'admin', environment: 'production', route: '/test', action: 'search', metric: 'INP', pageSize: 100, count: 40, p75: 500, threshold: 200, state: 'breach' as const, windowEnd: new Date().toISOString(), windows: 2 }
  service.alerts = async () => [row]
  failWrite = true
  await assert.rejects((service as any).publishAlerts('lease'), /write failed/)
  assert.equal(states.size, 0)
  failWrite = false; calls.length = 0
  await (service as any).publishAlerts('lease')
  assert.deepEqual(calls, ['persist', 'dedup'])
  calls.length = 0
  await (service as any).publishAlerts('lease')
  assert.deepEqual(calls, [])
  service.alerts = async () => [{ ...row, state: 'healthy' }]
  await (service as any).publishAlerts('lease')
  assert.equal((rows.values().next().value as any).state, 'healthy')
  service.alerts = async () => [{ ...row, route: '/never-breached', state: 'healthy' }]
  await (service as any).publishAlerts('lease')
  assert.equal(rows.size, 1)
})

test('real Nest HTTP honors platform isolation, JSON bounds including chunked data, and query DTOs', async () => {
  let accepted = 0
  const service = new FrontendObservabilityService(null, { eval: async () => 1 } as never, { insert: async (_table, rows) => { accepted += rows.length } } as never, null)
  service.getConfig = async () => rules.defaultFrontendConfig()
  service.summary = async query => ({ rows: [], total: 0, requestPage: query.page, requestLimit: query.limit }) as never
  const testing = await Test.createTestingModule({ controllers: [FrontendObservabilityController], providers: [{ provide: FrontendObservabilityService, useValue: service }] }).compile()
  const app = testing.createNestApplication<NestExpressApplication>({ bodyParser: false, logger: false })
  app.setGlobalPrefix('api')
  app.use(frontendTelemetryCors(service, '/api'))
  app.use('/api/monitor/frontend/events', frontendTelemetryBodyParser)
  app.use(express.json())
  app.use((req, _res, next) => { req.user = { userId: 1, tenantId: Number(req.get('x-test-tenant') ?? 5) }; next() })
  app.useGlobalPipes(new ValidationPipe({ transform: true, whitelist: true }))
  app.useGlobalGuards(new RolePermissionAuthGuard(new Reflector(), { get: async () => '["*:*:*"]' } as never))
  await app.listen(0, '127.0.0.1')
  try {
    const origin = await app.getUrl(), endpoint = origin + '/api/monitor/frontend/events'
    const live = input(); live.events[0].occurredAt = Date.now(); live.events[0].updatedAt = Date.now()
    const preflight = await fetch(endpoint, { method: 'OPTIONS', headers: { origin, 'access-control-request-method': 'POST', 'access-control-request-headers': 'content-type' } })
    assert.equal(preflight.status, 204)
    assert.equal(preflight.headers.get('access-control-allow-origin'), origin)
    assert.equal((await fetch(endpoint, { method: 'POST', headers: { origin, 'content-type': 'application/json' }, body: JSON.stringify(live) })).status, 200)
    assert.equal(accepted, 1)
    assert.equal((await fetch(endpoint, { method: 'POST', headers: { origin, 'content-type': 'text/plain' }, body: '{}' })).status, 415)
    assert.equal((await fetch(endpoint, { method: 'POST', headers: { origin: 'https://unregistered.invalid', 'content-type': 'application/json' }, body: JSON.stringify(live) })).status, 403)
    assert.equal((await fetch(endpoint, { method: 'POST', headers: { origin, 'content-type': 'application/json' }, body: JSON.stringify({ ...live, unknown: 'x'.repeat(65536) }) })).status, 413)
    const chunkedStatus = await new Promise<number>((resolve, reject) => {
      const request = httpRequest(endpoint, { method: 'POST', headers: { origin, 'content-type': 'application/json', 'transfer-encoding': 'chunked' } }, response => { response.resume(); resolve(response.statusCode) })
      request.on('error', reject)
      request.write('{"padding":"'); request.write('x'.repeat(66000)); request.end('"}')
    })
    assert.equal(chunkedStatus, 413)
    assert.equal(accepted, 1)
    const summary = origin + '/api/monitor/frontend/summary'
    assert.equal((await fetch(summary, { headers: { 'x-test-tenant': '9' } })).status, 403)
    const allowed = await fetch(summary + '?limit=1000&page=2', { headers: { 'x-test-tenant': '0' } })
    assert.equal(allowed.status, 200)
    assert.deepEqual(await allowed.json(), { rows: [], total: 0, requestPage: 2, requestLimit: 1000 })
    assert.equal((await fetch(summary + '?limit=1001', { headers: { 'x-test-tenant': '0' } })).status, 400)
  } finally { await app.close() }
})

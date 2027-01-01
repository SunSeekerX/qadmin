import assert from 'node:assert/strict'
import { EventEmitter } from 'node:events'
import { test } from 'node:test'
import { setImmediate } from 'node:timers/promises'

import { MonDashboardController } from './mon_dashboard.controller'
import { MonDashboardStreamService } from './mon_dashboard_stream.service'

test('worker SSE accepts resource-only grants, filters unrelated changes and closes on revocation or invalid session', async t => {
  t.mock.timers.enable({ apis: ['setInterval', 'setTimeout', 'Date'] })
  assert.deepEqual(Reflect.getMetadata('common:permission', MonDashboardController.prototype.workerStream).permissionArr, ['monitor:resource:list'])
  let cpu = 1, rss = 100, samples = 0, valid = true, expiresAt: number | undefined
  let permissions = ['monitor:resource:list']
  const buildPayload = () => ({ userId: 7, pv: 1, tenantId: 0, ...(expiresAt === undefined ? {} : { exp: expiresAt }) })
  const dependencies = [
    { getCpu: async () => ({ used: cpu }), getMem: async () => ({ privateHostValue: true }), getSys: async () => ({}), getSysFiles: async () => [], getNode: () => ({}) },
    { getMysqlStatus: async () => { samples++; return { privateDatabaseValue: true } }, getRedisInfo: async () => ({}) },
    { getMetrics: async () => ({ privateProcessValue: true }) },
    { getAllWorkerMetrics: async () => ({ workers: [{ id: 'worker', lang: 'go' }], metrics: { worker: { memory: { rss } } } }) },
    { getOverview: async () => ({ privateClickhouseValue: true }) },
    {
      verifyToken: () => buildPayload(),
      verifyAndValidateSession: async () => { if (!valid) throw new Error('fixture session revoked'); return buildPayload() },
    },
    { get: async () => JSON.stringify(permissions) },
  ]
  const streamService = new MonDashboardStreamService(...dependencies as unknown as ConstructorParameters<typeof MonDashboardStreamService>)
  const controller = new MonDashboardController(streamService)
  t.mock.method((streamService as unknown as { logger: { error(...values: unknown[]): void } }).logger, 'error', () => {})
  const responses: StreamResponse[] = [], work: Promise<void>[] = []
  const open = () => {
    const response = new StreamResponse()
    responses.push(response)
    const task = controller.workerStream(Object.assign(new EventEmitter(), { headers: { authorization: 'Bearer fixture' } }) as unknown as Parameters<typeof controller.workerStream>[0], response as unknown as Parameters<typeof controller.workerStream>[1])
    work.push(task)
    return { response, task }
  }
  const dataFrames = (response: StreamResponse) => response.frames.filter(frame => frame.startsWith('event:'))
  const payload = (frame: string) => JSON.parse(frame.split('data: ')[1])
  try {
    const first = open()
    t.mock.timers.tick(0); await setImmediate()
    assert.equal(samples, 1)
    assert.match(dataFrames(first.response)[0], /^event: snapshot/)
    assert.deepEqual(Object.keys(payload(dataFrames(first.response)[0])), ['cluster'])
    assert.equal(payload(dataFrames(first.response)[0]).cluster.metrics.worker.memory.rss, 100)
    cpu = 2
    t.mock.timers.tick(5000); await setImmediate()
    assert.equal(dataFrames(first.response).length, 1)
    rss = 200
    t.mock.timers.tick(5000); await setImmediate()
    assert.match(dataFrames(first.response)[1], /^event: patch/)
    assert.deepEqual(Object.keys(payload(dataFrames(first.response)[1])), ['cluster'])
    assert.equal(payload(dataFrames(first.response)[1]).cluster.metrics.worker.memory.rss, 200)
    permissions = []
    t.mock.timers.tick(5000); await setImmediate(); await first.task
    assert.equal(first.response.writableEnded, true, 'resource permission revocation closes on the next heartbeat')
    permissions = ['monitor:resource:list']
    const second = open()
    t.mock.timers.tick(0); await setImmediate()
    assert.match(dataFrames(second.response)[0], /^event: snapshot/)
    assert.equal(payload(dataFrames(second.response)[0]).cluster.metrics.worker.memory.rss, 200)
    valid = false; rss = 300
    t.mock.timers.tick(5000); await setImmediate(); await second.task
    assert.equal(dataFrames(second.response).length, 1, 'revoked sessions receive no additional worker data')
    assert.equal(second.response.writableEnded, true)
    valid = true; expiresAt = Date.now() / 1000 + 1
    const expiring = open()
    t.mock.timers.tick(0); await setImmediate()
    t.mock.timers.tick(1000); await expiring.task
    assert.equal(expiring.response.writableEnded, true)
    assert.equal((streamService as unknown as { streams: Set<AbortController> }).streams.size, 0)
    const lastSamples = samples
    t.mock.timers.tick(5000); await setImmediate()
    assert.equal(samples, lastSamples)
  } finally {
    for (const response of responses) response.emit('close')
    streamService.onModuleDestroy()
    await Promise.all(work)
  }
})


class StreamResponse extends EventEmitter {
  headers = new Map<string, string>()
  frames: string[] = []
  writableEnded = false
  setHeader(name: string, value: string) { this.headers.set(name, value) }
  flushHeaders() {}
  write(value: string) { this.frames.push(value); return true }
  end() { this.writableEnded = true }
}

test('dashboard SSE shares sampling, sends only changes, and stops after the last disconnect', async t => {
  t.mock.timers.enable({ apis: ['setInterval', 'setTimeout', 'Date'] })
  let samples = 0, cpu = 1
  const dependencies = [
    { getCpu: async () => ({ used: cpu }), getMem: async () => ({}), getSys: async () => ({}), getSysFiles: async () => [], getNode: () => ({ version: 'fixture' }) },
    { getMysqlStatus: async () => { samples++; return {} }, getRedisInfo: async () => ({}) },
    { getMetrics: async () => ({}) }, { getAllWorkerMetrics: async () => ({}) }, { getOverview: async () => ({}) },
    {
      verifyToken: () => ({ userId: 1, pv: 1, tenantId: 0 }),
      verifyAndValidateSession: async () => ({ userId: 1, pv: 1, tenantId: 0 }),
    },
    { get: async () => JSON.stringify(['monitor:dashboard:query']) },
  ]
  const streamService = new MonDashboardStreamService(...dependencies as unknown as ConstructorParameters<typeof MonDashboardStreamService>)
  const controller = new MonDashboardController(streamService)
  const first = new StreamResponse(), second = new StreamResponse()
  const stream = (response: StreamResponse) => controller.stream(Object.assign(new EventEmitter(), { headers: { authorization: 'Bearer fixture' } }) as unknown as Parameters<typeof controller.stream>[0], response as unknown as Parameters<typeof controller.stream>[1])
  const firstWork = stream(first), secondWork = stream(second)
  try {
    t.mock.timers.tick(0)
    await setImmediate()
    assert.equal(samples, 1)
    assert.equal(first.frames.length, 1)
    assert.match(first.frames[0], /^event: snapshot/)
    assert.equal(second.frames[0], first.frames[0])
    assert.equal(first.headers.get('X-Accel-Buffering'), 'no')
    t.mock.timers.tick(5000)
    await setImmediate()
    assert.equal(samples, 2)
    assert.equal(first.frames.length, 1, 'unchanged data must not be sent again')
    cpu = 2
    t.mock.timers.tick(5000)
    await setImmediate()
    assert.equal(samples, 3)
    assert.match(first.frames[1], /^event: patch/)
    const patch = JSON.parse(first.frames[1].split('data: ')[1])
    assert.deepEqual(Object.keys(patch), ['server'])
    assert.equal(patch.server.cpu.used, 2)
    first.emit('close')
    streamService.onModuleDestroy()
    await Promise.all([firstWork, secondWork])
    t.mock.timers.tick(5000)
    await setImmediate()
    assert.equal(samples, 3, 'no remaining client means no background sampling')
  } finally {
    first.emit('close'); second.emit('close')
    await Promise.all([firstWork, secondWork])
  }
})

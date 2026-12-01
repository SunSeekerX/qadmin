import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'
import vm from 'node:vm'

import { applyWorkerMetrics } from './worker_metrics.js'

test('worker updates preserve unchanged rows and apply additions, removals, and metrics', () => {
  const current = { workers: [{ id: 'a', pid: 1 }, { id: 'b', pid: 2 }], metrics: { a: { rss: 1 }, b: { rss: 2 } } }
  const first = current.workers[0], list = current.workers
  applyWorkerMetrics(current, { workers: [{ id: 'a', pid: 1 }, { id: 'b', pid: 2 }], metrics: { a: { rss: 3 }, b: { rss: 2 } } })
  assert.equal(current.workers, list)
  assert.equal(current.workers[0], first)
  assert.equal(current.metrics.a.rss, 3)
  applyWorkerMetrics(current, { workers: [{ id: 'a', pid: 4 }, { id: 'c', pid: 3 }], metrics: { a: { rss: 4 }, c: { rss: 5 } } })
  assert.equal(current.workers[0], first)
  assert.equal(first.pid, 4)
  assert.equal(current.metrics.b, undefined)
})

test('worker stream applies frames, reconnects, rejects stale accounts and stops on leave', async () => {
  const hooks = {}, watchers = [], requests = [], timers = new Map()
  const fakeVue = {
    ref: value => ({ value }), computed: getter => ({ get value() { return getter() } }),
    watch: (sources, callback) => watchers.push(callback),
    onMounted: callback => { hooks.mounted = callback },
    onActivated: callback => { hooks.activated = callback },
    onDeactivated: callback => { hooks.deactivated = callback },
    onBeforeUnmount: callback => { hooks.unmount = callback },
  }
  const document = { hidden: false, addEventListener: (name, callback) => { hooks[name] = callback }, removeEventListener: name => { delete hooks[name] } }
  const readJsonEventStreamApi = (config, options) => new Promise((resolve, reject) => {
    requests.push({ config, ...options, reject })
    options.signal.addEventListener('abort', () => reject(options.signal.reason), { once: true })
  })
  const source = readFileSync(new URL('../../../libs/use_dashboard_stream.js', import.meta.url), 'utf8')
    .replace(/^import .*$/gm, '').replace('export const useDashboardStream', 'globalThis.useDashboardStream')
  const scope = { Vue: fakeVue, ...fakeVue, readJsonEventStreamApi, document, AbortController, setTimeout: callback => { const id = timers.size + 1; timers.set(id, callback); return id }, clearTimeout: id => timers.delete(id) }
  vm.runInNewContext(source, scope)
  let token = 'first', resets = 0
  const received = []
  scope.useDashboardStream((data, event) => received.push({ data, event }), { token: () => token, source: () => '/api', url: '/monitor/dashboard/worker-stream', reset: () => { resets++; received.length = 0 } })
  const settle = async () => { await Promise.resolve(); await Promise.resolve(); await Promise.resolve() }
  hooks.mounted()
  assert.equal(requests.length, 1)
  assert.equal(requests[0].config.url, '/monitor/dashboard/worker-stream')
  requests[0].onEvent('snapshot', { cluster: { cpu: 1 } })
  requests[0].onEvent('patch', { cluster: { cpu: 2 } })
  assert.equal(received.at(-1).data.cluster.cpu, 2)
  requests[0].reject(new Error('disconnected')); await settle()
  const retry = [...timers.values()][0]; timers.clear(); retry(); await settle()
  assert.equal(requests.length, 2)
  requests[1].onEvent('snapshot', { cluster: { cpu: 3 } })
  token = 'second'; watchers[0](); await settle()
  assert.equal(resets, 1)
  assert.equal(requests[1].signal.aborted, true)
  requests[1].onEvent('patch', { cluster: { cpu: 999 } })
  assert.equal(received.length, 0)
  requests[2].onEvent('snapshot', { cluster: { cpu: 4 } })
  assert.equal(received[0].data.cluster.cpu, 4)
  hooks.deactivated(); await settle()
  assert.equal(requests[2].signal.aborted, true)
  hooks.activated(); await settle()
  assert.equal(requests.length, 4)
  hooks.unmount(); await settle()
  assert.equal(requests[3].signal.aborted, true)
  assert.equal(timers.size, 0)
  assert.equal(hooks.visibilitychange, undefined)
})


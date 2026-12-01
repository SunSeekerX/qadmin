import assert from 'node:assert/strict'
import { spawn } from 'node:child_process'
import { createServer } from 'node:net'
import { mkdir, writeFile } from 'node:fs/promises'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

assert.equal(process.platform, 'win32')
const tenantOnly = process.argv.includes('--tenant-only')
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../../..')
const output = path.join(root, '.agent_tmp/20261129_worker_native')
await mkdir(output, { recursive: true })
const deps = path.join(root, '.agent_tmp/20261102_frontend_native/installed/x64-windows')
const wait = milliseconds => new Promise(resolve => setTimeout(resolve, milliseconds))
const freePort = async () => {
  const server = createServer()
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve))
  const port = server.address().port
  await new Promise(resolve => server.close(resolve))
  return port
}
const until = async (check, label, timeout = 9000) => {
  const started = Date.now()
  while (!await check()) {
    if (Date.now() - started >= timeout) throw new Error('Timed out: ' + label)
    await wait(30)
  }
}
const readStream = async (base, backend, token = 'worker') => {
  const controller = new AbortController()
  const response = await fetch(base + '/api-' + backend + '/monitor/dashboard/worker-stream', { headers: { Authorization: 'Bearer ' + token }, signal: controller.signal })
  const state = { response, controller, frames: [], heartbeats: 0, closed: false }
  if (response.status !== 200) return state
  assert.match(response.headers.get('content-type'), /text\/event-stream/)
  const reader = response.body.getReader()
  state.work = (async () => {
    const decoder = new TextDecoder()
    let pending = ''
    try {
      while (true) {
        const chunk = await reader.read()
        if (chunk.done) break
        pending += decoder.decode(chunk.value, { stream: true })
        let boundary
        while ((boundary = pending.indexOf('\n\n')) >= 0) {
          const frame = pending.slice(0, boundary)
          pending = pending.slice(boundary + 2)
          if (frame.startsWith(':')) { state.heartbeats++; continue }
          const event = frame.match(/^event: (.+)$/m)?.[1]
          const raw = frame.match(/^data: (.+)$/m)?.[1]
          if (raw) state.frames.push({ event, data: JSON.parse(raw) })
        }
      }
    } catch (error) {
      if (!controller.signal.aborted) throw error
    } finally { state.closed = true; reader.releaseLock() }
  })()
  return state
}
const verify = async backend => {
  const port = await freePort()
  const base = 'http://127.0.0.1:' + port
  const executable = path.join(output, 'build/Release', 'worker_' + backend + '_fixture.exe')
  const child = spawn(executable, [String(port)], { cwd: root, env: { ...process.env, PATH: path.join(deps, 'bin') + ';' + process.env.PATH }, windowsHide: true })
  let log = ''
  child.stdout.on('data', data => { log += data })
  child.stderr.on('data', data => { log += data })
  let exitCode = undefined
  child.on('exit', code => { exitCode = code })
  const streams = []
  try {
    await until(async () => { try { return (await fetch(base + '/fixture/state')).ok } catch { if (exitCode !== undefined) throw new Error(log); return false } }, backend + ' startup')
    const denied = await readStream(base, backend, 'dashboard')
    assert.equal(denied.response.status, 403)
    const first = await readStream(base, backend), second = await readStream(base, backend)
    streams.push(first, second)
    await until(() => first.frames.length === 1 && second.frames.length === 1, backend + ' initial snapshots')
    const initial = await (await fetch(base + '/fixture/state')).json()
    assert.equal(initial.samples, 1, 'both subscribers use one shared sample')
    assert.equal(first.frames[0].event, 'snapshot')
    assert.deepEqual(Object.keys(first.frames[0].data), ['cluster'])
    assert.equal(first.frames[0].data.cluster.metrics.value, 101)
    if (tenantOnly) {
      await fetch(base + '/fixture/tenant-expire')
      await until(() => first.closed && second.closed, backend + ' tenant expiry closes live streams')
      await Promise.all(streams.map(stream => stream.work))
      const expired = await readStream(base, backend)
      assert.equal(expired.response.status, 403)
      await fetch(base + '/fixture/restore')
      const restored = await readStream(base, backend)
      streams.push(restored)
      await until(() => restored.frames.length === 1, backend + ' restored tenant snapshot')
      assert.equal(restored.frames[0].event, 'snapshot')
      restored.controller.abort()
      await restored.work
      await fetch(base + '/fixture/stop')
      await until(() => exitCode !== undefined, backend + ' graceful shutdown', 3000)
      assert.equal(exitCode, 0)
      return { backend, pid: child.pid, passed: true, exitCode, checks: ['nonzero tenant expiry closes active stream', 'expired tenant cannot reconnect', 'restored tenant receives snapshot'] }
    }
    await fetch(base + '/fixture/value?value=202')
    await until(() => first.frames.length === 2 && second.frames.length === 2, backend + ' changed patch')
    assert.equal(first.frames[1].event, 'patch')
    assert.equal(first.frames[1].data.cluster.metrics.value, 202)
    assert.deepEqual(second.frames[1], first.frames[1])
    await wait(5300)
    assert.equal(first.frames.length, 2, 'unchanged samples produce no duplicate data')
    await until(() => first.heartbeats > 0 && second.heartbeats > 0, backend + ' heartbeat without duplicate data', 11000)
    assert.equal(first.frames.length, 2)
    await fetch(base + '/fixture/revoke')
    await until(() => first.closed && second.closed, backend + ' live session revocation')
    await Promise.all(streams.map(stream => stream.work))
    await fetch(base + '/fixture/value?value=303')
    await fetch(base + '/fixture/restore')
    const reconnect = await readStream(base, backend)
    streams.push(reconnect)
    await until(() => reconnect.frames.length === 1, backend + ' reconnect snapshot')
    assert.equal(reconnect.frames[0].event, 'snapshot')
    assert.equal(reconnect.frames[0].data.cluster.metrics.value, 303)
    reconnect.controller.abort()
    await reconnect.work
    await wait(16000)
    const idle = await (await fetch(base + '/fixture/state')).json()
    await wait(5300)
    const afterIdle = await (await fetch(base + '/fixture/state')).json()
    assert.equal(afterIdle.samples, idle.samples, 'sampling stops after last disconnect')
    await fetch(base + '/fixture/stop')
    await until(() => exitCode !== undefined, backend + ' graceful shutdown', 3000)
    assert.equal(exitCode, 0)
    return { backend, port, pid: child.pid, passed: true, initialSamples: initial.samples, finalSamples: afterIdle.samples, exitCode, checks: ['resource permission', 'shared snapshot', 'patch only changes', 'cluster only', 'heartbeat', 'revocation close', 'reconnect snapshot', 'disconnect stops sampling', 'graceful shutdown'] }
  } finally {
    for (const stream of streams) stream.controller.abort()
    if (exitCode === undefined) {
      try { await fetch(base + '/fixture/stop', { signal: AbortSignal.timeout(2000) }) } catch {}
      await wait(300)
      if (exitCode === undefined) child.kill()
    }
    await writeFile(path.join(output, backend + '_fixture.log'), log)
  }
}
const settled = await Promise.allSettled(['c', 'cpp'].map(verify))
const failures = settled.filter(result => result.status === 'rejected')
if (failures.length) throw new AggregateError(failures.map(result => result.reason), 'Native worker stream checks failed')
const results = settled.map(result => result.value)
await writeFile(path.join(output, tenantOnly ? 'results_tenant.json' : 'results.json'), JSON.stringify(results, null, 2))
console.log(JSON.stringify(results))

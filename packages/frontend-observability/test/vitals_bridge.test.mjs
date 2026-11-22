import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'
import test from 'node:test'

test('restore bridge precedes synchronous library capture reports even after resubscription', async () => {
  const source = await readFile(new URL('../src/vitals.js', import.meta.url), 'utf8')
  const listeners = []
  const addEventListener = (type, listener, capture) => { assert.equal(type, 'pageshow'); assert.equal(capture, true); listeners.push(listener) }
  let installs = 0
  const observe = report => {
    installs++
    addEventListener('pageshow', event => {
      if (event.persisted) report({ name: 'TTFB', navigationType: 'back-forward-cache', id: `restore-${installs}`, value: 0 })
    }, true)
  }
  // Inject only the external library boundary. Execute the actual bridge source and ordering logic.
  const bridge = new Function('addEventListener', 'observe', source
    .replace(/^import[^\n]+\n/, 'const [onCLS, onFCP, onINP, onLCP, onTTFB] = Array(5).fill(observe)\n')
    .replace('export const subscribeVitals', 'const subscribeVitals') + '\nreturn {subscribeVitals}')
  const { subscribeVitals } = bridge(addEventListener, observe)
  const values = []
  let route = 'a'
  const first = subscribeVitals(() => values.push(route), () => { route = 'b' })
  for (const listener of listeners) listener({ persisted: true })
  assert.deepEqual(values, Array(5).fill('b'))
  first()
  values.length = 0
  route = 'c'
  const second = subscribeVitals(() => values.push(route), () => { route = 'd' })
  assert.equal(installs, 5)
  assert.equal(listeners.length, 6)
  for (const listener of listeners) listener({ persisted: true })
  assert.deepEqual(values, Array(5).fill('d'))
  second()
  values.length = 0
  for (const listener of listeners) listener({ persisted: true })
  assert.deepEqual(values, [])
})

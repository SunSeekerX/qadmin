import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'
import { SourceTextModule, SyntheticModule, createContext } from 'node:vm'
import { test } from 'node:test'

const fixture = async response => {
  const metrics = []
  const context = createContext({ performance, fetch: async () => response, setTimeout, clearTimeout, AbortController, DOMException, FormData, URLSearchParams })
  const module = new SourceTextModule(await readFile(new URL('./http.js', import.meta.url), 'utf8'), { context })
  await module.link(name => {
    const exports = name.includes('client_error') ? { createClientRequestId: () => 'fixture-id', reportApiError: () => {} } : {
      captureFrontendContext: () => ({ route: '/before' }), recordFrontendHttp: value => metrics.push(value),
    }
    return new SyntheticModule(Object.keys(exports), function () { for (const [key, value] of Object.entries(exports)) this.setExport(key, value) }, { context })
  })
  await module.evaluate()
  return { request: module.namespace.createHttp(), metrics }
}

test('HTTP 200 business failure preserves return value and status while marking failed phase', async () => {
  const f = await fixture(new Response(JSON.stringify({ code: 500, msg: 'business failure' }), { status: 200 }))
  const result = await f.request({ url: '/query' })
  assert.equal(result.code, 500)
  assert.equal(f.metrics.length, 1)
  assert.equal(f.metrics[0].status, 200)
  assert.equal(f.metrics[0].phase, 'error')
  assert.equal(f.metrics[0].route, '/before')
})
test('a response body failure remains a failed request even after successful headers', async () => {
  const f = await fixture({ status: 200, ok: true, headers: new Headers(), text: async () => { throw Error('body disconnected') } })
  assert.equal((await f.request({ url: '/query' })).code, 0)
  assert.equal(f.metrics[0].status, 200)
  assert.equal(f.metrics[0].phase, 'error')
})
test('stream transfer records headers only without consuming the body', async () => {
  let reads = 0
  const response = { status: 200, ok: true, headers: new Headers(), text: () => { reads++; throw Error('body must not be read') } }
  const f = await fixture(response)
  assert.equal(await f.request({ url: '/stream', responseType: 'response' }), response)
  assert.equal(reads, 0)
  assert.equal(f.metrics[0].phase, 'headers')
})

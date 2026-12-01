import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'

const source = readFileSync(new URL('./json_event_stream.js', import.meta.url), 'utf8').replace(/^import .*$/gm, '').replace('export const readJsonEventStreamApi', 'const readJsonEventStreamApi')
const readerFor = body => new Function('request', 'createRealtimeUpdater', 'console', source + '\nreturn readJsonEventStreamApi')(async () => Response.json(body), () => update => update(), { error: () => {} })

test('semantic permission denial in a successful HTTP envelope terminates worker reconnection as 403', async () => {
  const read = readerFor({ code: 500, errCode: 'FORBIDDEN_ACCESS', msg: '无权查看资源' })
  await assert.rejects(read({ url: '/monitor/dashboard/worker-stream' }, { onEvent: () => assert.fail('denied response must not publish a frame') }), error => error.status === 403 && error.message === '无权查看资源')
})

test('numeric authorization failures and temporary server errors retain distinct statuses', async () => {
  for (const code of [401, 403, 500]) {
    const read = readerFor({ code, msg: 'fixture' })
    await assert.rejects(read({ url: '/monitor/dashboard/worker-stream' }, { onEvent: () => {} }), error => error.status === (code === 500 ? 200 : code))
  }
})

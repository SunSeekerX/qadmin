import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'
import test from 'node:test'
import { computed, ref } from 'vue'

const source = await readFile(new URL('./proxies_tab.vue', import.meta.url), 'utf8')
const setup = source.slice(source.indexOf('const importDialogVisible ='), source.indexOf('const resetProxyForm ='))
const instantiate = new Function('ref', 'computed', 'httpApis', 'ElMessage',
  setup + '\nreturn { openImportDialog, endImportSession, parsedProxies, handleBatchCheck, importBusy }')

test('重开后相同代理的旧检查结果不能污染新批次或弹出提示', async () => {
  const old = Promise.withResolvers()
  const next = Promise.withResolvers()
  const checks = [old, next]
  const messages = []
  const api = { batchCheckProxyUrlsApi: () => checks.shift().promise }
  const dialog = instantiate(ref, computed, api, { success: msg => messages.push(msg) })
  const url = 'http://example.invalid:1234'
  const start = () => {
    dialog.openImportDialog()
    dialog.parsedProxies.value = [{ url }]
    return dialog.handleBatchCheck()
  }
  const first = start()
  dialog.endImportSession()
  const second = start()
  old.resolve({ data: { results: [{ url, healthy: true }] } })
  await first
  assert.equal(dialog.importBusy.value, true)
  assert.equal(dialog.parsedProxies.value[0]._healthy, undefined)
  assert.equal(messages.length, 0)
  next.resolve({ data: { results: [{ url, healthy: false }] } })
  await second
  assert.equal(dialog.importBusy.value, false)
  assert.equal(dialog.parsedProxies.value[0]._healthy, false)
  assert.equal(messages.length, 1)
})

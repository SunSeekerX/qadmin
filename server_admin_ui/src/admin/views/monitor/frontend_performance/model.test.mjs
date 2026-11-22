import assert from 'node:assert/strict'
import test from 'node:test'
import { reactive } from 'vue'

import { compareValue, configDraft, configPayload, errorRateText, metricText, pageSizeLabel, parsePageSizeFilter, validateConfig } from './model.js'

const config = () => ({ enabled: true, projects: [{ id: 'qadmin', name: '项目', enabled: true, origins: [] }], alerts: { enabled: true, minSamples: 20, windowMinutes: 15, consecutiveWindows: 2, thresholds: { INP: 200, CLS: 0.1 } } })

test('reactive config can be saved without cloning proxies or changing the loaded config', () => {
  const original = config()
  const form = reactive(configDraft(original))
  form.projects[0].name = '更新后的项目'
  form.projects[0].originsText = 'https://a.example\nhttps://a.example\nhttps://b.example'
  form.alerts.thresholds.INP = 300
  const payload = configPayload(form)
  assert.deepEqual(payload.projects[0].origins, ['https://a.example', 'https://b.example'])
  assert.equal(payload.alerts.thresholds.INP, 300)
  assert.equal(original.alerts.thresholds.INP, 200)
  assert.equal(original.projects[0].name, '项目')
  assert.equal(validateConfig(payload), '')
})

test('missing observations and a zero baseline are not converted to zero or infinite improvement', () => {
  assert.equal(metricText(null, 'INP'), '-')
  assert.equal(metricText(0, 'INP'), '0 ms')
  assert.equal(metricText(0.12345, 'CLS'), '0.12345')
  assert.equal(compareValue(50, null), null)
  assert.equal(compareValue(50, 0), null)
  assert.equal(compareValue(50, 100), -50)
})

test('config rejects ambiguous origins, duplicate project IDs and unsupported alert windows', () => {
  const value = config()
  value.projects[0].origins = ['https://a.example/path']
  assert.match(validateConfig(value), /来源/)
  value.projects[0].origins = []
  value.projects.push({ ...value.projects[0] })
  assert.match(validateConfig(value), /重复/)
  value.projects.pop()
  value.alerts.consecutiveWindows = 1
  assert.match(validateConfig(value), /连续窗口/)
})

test('page-size filters distinguish all, unspecified and a concrete number of rows', () => {
  assert.equal(parsePageSizeFilter(''), undefined)
  assert.equal(parsePageSizeFilter(0), 0)
  assert.equal(parsePageSizeFilter('500'), 500)
  assert.equal(parsePageSizeFilter(1000), 1000)
  assert.throws(() => parsePageSizeFilter(1001), /0-1000/)
  assert.throws(() => parsePageSizeFilter(12.5), /整数/)
  assert.equal(pageSizeLabel(0), '未指定')
  assert.equal(pageSizeLabel(500), '500 行')
})

test('HTTP failure rate displays missing values separately from a healthy zero', () => {
  assert.equal(errorRateText(null), '-')
  assert.equal(errorRateText(undefined), '-')
  assert.equal(errorRateText(0), '0%')
  assert.equal(errorRateText(0.125), '12.5%')
})

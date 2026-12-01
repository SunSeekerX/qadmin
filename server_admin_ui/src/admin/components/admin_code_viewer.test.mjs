import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'
import { compileScript, parse } from '@vue/compiler-sfc'
import { computed, reactive, ref } from 'vue'

import { inspectJsonPreview } from '../libs/json_preview.js'

const source = readFileSync(new URL('./admin_code_viewer.vue', import.meta.url), 'utf8')
const { descriptor } = parse(source, { filename: 'admin_code_viewer.vue' })
const script = compileScript(descriptor, { id: 'json_preview_test', genDefaultAs: 'component' }).content.replace(/^import .*$/gm, '')
const createViewer = value => {
  const copied = []
  const component = new Function('computed', 'ref', 'inspectJsonPreview', 'copyToClipboard', script + '\nreturn component')(computed, ref, inspectJsonPreview, value => copied.push(value))
  const props = reactive({ value, defaultTree: true, searchable: true })
  return { props, copied, state: component.setup(props, { expose: () => {} }) }
}

test('raw view and copy preserve large integers, decimal precision, duplicate keys and whitespace', () => {
  const value = ' \n{"id":9223372036854775807,"amount":1234567890.123456789,"x":1,"x":2}\n '
  const { state, copied } = createViewer(value)
  assert.equal(state.rawText.value, value)
  assert.equal(state.filteredText.value, value)
  assert.deepEqual(state.topEntries.value.map(entry => entry.display), ['9223372036854775807', '1234567890.123456789', '1', '2'])
  assert.equal(new Set(state.topEntries.value.map(entry => entry.id)).size, 4)
  state.treeMode.value = false
  state.copyAll()
  assert.deepEqual(copied, [value])
})

test('folding preserves nested numeric literals and escaped delimiters', () => {
  const nested = '{"text":"comma, colon: quote\\" brace}","ids":[9223372036854775807,1e400,-0]}'
  const value = '{"a:b":' + nested + ',"flag":false,"nothing":null}'
  const preview = inspectJsonPreview(value)
  assert.equal(preview.entries.length, 3)
  assert.equal(preview.entries[0].key, 'a:b')
  assert.equal(preview.entries[0].formatted, nested)
  assert.equal(preview.entries[0].meta, '{2}')
  assert.equal(preview.entries[1].valueType, 'boolean')
  assert.equal(preview.entries[2].valueType, 'null')
  const array = inspectJsonPreview('[{"nested":[]},9223372036854775807,"[,]:"]')
  assert.equal(array.isArray, true)
  assert.deepEqual(array.entries.map(entry => entry.key), ['[0]', '[1]', '[2]'])
  assert.equal(array.entries[1].display, '9223372036854775807')
  assert.equal(array.entries[2].display, '"[,]:"')
})

test('invalid JSON and ordinary logs remain exact text; empty containers stay valid', () => {
  for (const value of ['{"id":1,}', 'not JSON\nsecond line', '{"incomplete":']) {
    const { state, copied } = createViewer(value)
    assert.equal(state.isJson.value, false)
    assert.equal(state.rawText.value, value)
    state.copyAll()
    assert.deepEqual(copied, [value])
  }
  assert.deepEqual(inspectJsonPreview('{}').entries, [])
  assert.deepEqual(inspectJsonPreview('[ \n ]').entries, [])
})

test('changing records and searching do not replace the complete clipboard source', () => {
  const { props, state, copied } = createViewer({ id: '9223372036854775807' })
  assert.equal(state.topEntries.value[0].display, '"9223372036854775807"')
  const raw = '{\n  "id": 9223372036854775807,\n  "tag": "keep"\n}'
  props.value = raw
  state.keyword.value = 'tag'
  assert.equal(state.filteredText.value, '  "tag": "keep"')
  state.copyAll()
  assert.deepEqual(copied, [raw])
  assert.equal(state.topEntries.value[0].display, '9223372036854775807')
})


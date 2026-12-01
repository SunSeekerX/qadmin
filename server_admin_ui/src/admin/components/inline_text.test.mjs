import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'
import { compileScript, parse } from '@vue/compiler-sfc'
import * as vue from 'vue'

const source = readFileSync(new URL('./inline_text.vue', import.meta.url), 'utf8')
const { descriptor } = parse(source, { filename: 'inline_text.vue' })
const script = compileScript(descriptor, { id: 'inline_text_test', genDefaultAs: 'component', inlineTemplate: true }).content
const bindings = {
  Check: () => null, Close: () => null, Edit: () => null,
  ElMessage: { success() {} },
  CopyText: vue.defineComponent({ props: ['value'], setup: props => () => vue.h('span', String(props.value ?? '')) }),
  useAppStore: () => ({ size: 'small' }),
}
for (const match of script.matchAll(/import\s*\{([^}]+)\}\s*from\s*['"]vue['"]/g)) {
  for (const specifier of match[1].split(',')) {
    const [name, alias = name] = specifier.trim().split(/\s+as\s+/)
    bindings[alias] = vue[name]
  }
}
const component = new Function(...Object.keys(bindings), script.replace(/^import .*$/gm, '') + '\nreturn component')(...Object.values(bindings))

const flush = async () => { await vue.nextTick(); await new Promise(setImmediate); await vue.nextTick() }
const event = (values = {}) => ({
  key: '', isComposing: false, keyCode: 0, defaultPrevented: false,
  preventDefault() { this.defaultPrevented = true }, stopPropagation() {},
  ...values,
})
const fixture = (context, save = async () => ({ code: 200 })) => {
  const writes = []
  const row = vue.reactive({ name: '原值' })
  const node = (tag, text = '') => ({
    tag, text, children: [], parent: null, props: {},
    focus() { this.props.onFocus?.(event({ target: this })) },
    select() {},
  })
  const remove = child => {
    if (child.parent) child.parent.children.splice(child.parent.children.indexOf(child), 1)
    child.parent = null
  }
  const renderer = vue.createRenderer({
    createElement: node, createText: text => node('#text', text), createComment: text => node('#comment', text),
    patchProp: (element, key, previous, next) => { element.props[key] = next },
    insert: (child, parent, anchor) => {
      remove(child)
      const index = anchor ? parent.children.indexOf(anchor) : -1
      parent.children.splice(index < 0 ? parent.children.length : index, 0, child)
      child.parent = parent
    },
    remove,
    setText: (element, text) => { element.text = text },
    setElementText: (element, text) => { element.text = text; element.children = [] },
    parentNode: element => element.parent,
    nextSibling: element => element.parent?.children[element.parent.children.indexOf(element) + 1] ?? null,
  })
  const root = node('root')
  const app = renderer.createApp(component, {
    row, field: 'name', label: '名称',
    save: async value => { writes.push(value); return await save(value) },
  })
  app.component('ElIcon', { setup: (_, { slots }) => () => vue.h('span', slots.default?.()) })
  app.mount(root)
  context.after(() => app.unmount())
  const find = predicate => {
    const visit = element => predicate(element) ? element : element.children.map(visit).find(Boolean)
    return visit(root)
  }
  const input = () => find(element => element.tag === 'input')
  const open = async () => {
    const trigger = find(element => element.tag === 'button' && String(element.props.class).includes('inline-text-trigger'))
    await trigger.props.onClick(event())
    await vue.nextTick()
    return input()
  }
  const type = (element, value) => { element.value = value; element.props.onInput(event({ target: element })) }
  const finishComposition = (element, value) => {
    element.value = value
    element.props.onCompositionend(event({ target: element, data: value }))
  }
  return { row, writes, input, open, type, finishComposition, find }
}

test('IME Enter confirms the candidate without cancelling its default action or saving unfinished text', async context => {
  const view = fixture(context)
  const input = await view.open()
  input.props.onCompositionstart(event())
  view.type(input, 'zhong')
  const enter = event({ key: 'Enter', isComposing: true, keyCode: 229 })
  input.props.onKeydown(enter)
  await flush()
  assert.equal(enter.defaultPrevented, false)
  assert.deepEqual(view.writes, [])
  assert.equal(view.input(), input)
  view.finishComposition(input, '中文名称')
  view.type(input, '中文名称')
  await flush()
  assert.deepEqual(view.writes, [])
  const submit = event({ key: 'Enter' })
  input.props.onKeydown(submit)
  await flush()
  assert.equal(submit.defaultPrevented, true)
  assert.deepEqual(view.writes, ['中文名称'])
  assert.equal(view.row.name, '中文名称')
  assert.equal(view.input(), undefined)
})

test('composition state, isComposing, and legacy 229 independently protect candidate confirmation', async context => {
  const view = fixture(context)
  const input = await view.open()
  view.type(input, 'pending')
  for (const flags of [{ isComposing: true }, { keyCode: 229 }]) {
    const enter = event({ key: 'Enter', ...flags })
    input.props.onKeydown(enter)
    assert.equal(enter.defaultPrevented, false)
  }
  input.props.onCompositionstart(event())
  input.props.onKeydown(event({ key: 'Enter' }))
  await flush()
  assert.deepEqual(view.writes, [])
  assert.equal(view.input(), input)
})

test('blur before compositionend saves only the final composed value once', async context => {
  const view = fixture(context)
  const input = await view.open()
  input.props.onCompositionstart(event())
  view.type(input, 'zhong')
  input.props.onBlur(event())
  await flush()
  assert.deepEqual(view.writes, [])
  view.finishComposition(input, '中文')
  view.type(input, '中文')
  await flush()
  assert.deepEqual(view.writes, ['中文'])
  assert.equal(view.row.name, '中文')
})

test('compositionend before blur retains ordinary blur saving', async context => {
  const view = fixture(context)
  const input = await view.open()
  input.props.onCompositionstart(event())
  view.finishComposition(input, '最终文字')
  await flush()
  assert.deepEqual(view.writes, [])
  input.props.onBlur(event())
  await flush()
  assert.deepEqual(view.writes, ['最终文字'])
})

test('IME Escape stays with the candidate, while normal Escape still cancels editing', async context => {
  const view = fixture(context)
  const input = await view.open()
  input.props.onCompositionstart(event())
  view.type(input, 'zhong')
  const escape = event({ key: 'Escape', isComposing: true })
  input.props.onKeydown(escape)
  await flush()
  assert.equal(escape.defaultPrevented, false)
  assert.equal(view.input(), input)
  view.finishComposition(input, '中文')
  const cancel = event({ key: 'Escape' })
  input.props.onKeydown(cancel)
  await flush()
  assert.equal(cancel.defaultPrevented, true)
  assert.equal(view.input(), undefined)
  assert.deepEqual(view.writes, [])
  assert.equal(view.row.name, '原值')
})

test('failed save retains composed draft and error for an ordinary Enter retry', async context => {
  let attempts = 0
  const view = fixture(context, async () => ++attempts === 1 ? { code: 500, msg: '暂时无法保存' } : { code: 200 })
  const input = await view.open()
  input.props.onCompositionstart(event())
  view.finishComposition(input, '保留的中文')
  input.props.onKeydown(event({ key: 'Enter' }))
  await flush()
  assert.equal(view.input(), input)
  assert.equal(input.props.value, '保留的中文')
  assert.equal(input.props['aria-invalid'], true)
  assert.equal(view.row.name, '原值')
  input.props.onKeydown(event({ key: 'Enter' }))
  await flush()
  assert.deepEqual(view.writes, ['保留的中文', '保留的中文'])
  assert.equal(view.row.name, '保留的中文')
})

test('Enter followed by blur during persistence sends a single save', async context => {
  let resolveSave
  const pending = new Promise(resolve => { resolveSave = resolve })
  const view = fixture(context, () => pending)
  const input = await view.open()
  view.type(input, '普通修改')
  input.props.onKeydown(event({ key: 'Enter' }))
  input.props.onBlur(event())
  await flush()
  assert.deepEqual(view.writes, ['普通修改'])
  resolveSave({ code: 200 })
  await flush()
  assert.equal(view.row.name, '普通修改')
  assert.equal(view.input(), undefined)
})


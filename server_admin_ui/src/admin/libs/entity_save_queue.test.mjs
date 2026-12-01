import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'

const context = { token: 'test-token', baseApi: '/test-api', tenantId: 0 }
const queueSource = readFileSync(new URL('./entity_save_queue.js', import.meta.url), 'utf8')
const queueEntitySave = new Function('getToken', 'getBaseApi', 'storage', 'SysKeys',
  queueSource.replace(/^import .*\n/gm, '').replace('export const queueEntitySave', 'const queueEntitySave') + '; return queueEntitySave'
)(() => context.token, () => context.baseApi, { get: () => context.tenantId }, { tenantId: 'tenant' })

test('same entity saves read current state in order and different entities remain independent', async () => {
  let release
  const blocked = new Promise(resolve => { release = resolve })
  const state = { nickName: 'old', phonenumber: '13800000000' }
  const calls = []
  const first = queueEntitySave('test:user:1', async () => {
    calls.push('first')
    const snapshot = { ...state }
    await blocked
    Object.assign(state, snapshot, { nickName: 'new' })
  })
  const second = queueEntitySave('test:user:1', async () => {
    calls.push('second')
    Object.assign(state, { ...state }, { phonenumber: '13900000000' })
  })
  await queueEntitySave('test:user:2', async () => { calls.push('independent') })
  assert.deepEqual(calls, ['first', 'independent'])
  release()
  await Promise.all([first, second])
  assert.deepEqual(state, { nickName: 'new', phonenumber: '13900000000' })
  assert.deepEqual(calls, ['first', 'independent', 'second'])
})

test('a failed save rejects its caller but does not block queued or later saves', async () => {
  const failed = queueEntitySave('test:failure:1', async () => { throw new Error('save failed') })
  const next = queueEntitySave('test:failure:1', async () => 'next saved')
  await assert.rejects(failed, /save failed/)
  assert.equal(await next, 'next saved')
  assert.equal(await queueEntitySave('test:failure:1', async () => 'later saved'), 'later saved')
})

const userSource = readFileSync(new URL('../views/system/user/index.vue', import.meta.url), 'utf8')
const userSaveSource = userSource.match(/const saveUserField = [\s\S]*?\n\}\)/)?.[0]
const makeUserSave = api => new Function('queueEntitySave', 'user', 'libs', 'isProtectedUser', 'canEditUser', userSaveSource + '; return saveUserField')(queueEntitySave, api, api, row => Number(row.userId) === 1, () => true)

test('real user cell handlers serialize replaced row objects and preserve role/post assignments', async () => {
  let stored = { userId: 42, nickName: 'old', phonenumber: '13800000000' }
  const payloads = []
  const api = {
    getUser: async () => ({ code: 200, data: { user: { ...stored }, data: { ...stored }, roleIds: [3], postIds: [5] } }),
    updateUser: async payload => {
      await Promise.resolve()
      stored = { ...payload }
      payloads.push(payload)
      return { code: 200 }
    },
  }
  const save = makeUserSave(api)
  await Promise.all([save({ userId: 42 }, { nickName: 'new' }), save({ userId: 42 }, { phonenumber: '13900000000' })])
  assert.equal(stored.nickName, 'new')
  assert.equal(stored.phonenumber, '13900000000')
  assert.deepEqual(payloads.map(payload => payload.roleIds), [[3], [3]])
  assert.deepEqual(payloads.map(payload => payload.postIds), [[5], [5]])
  assert.ok(payloads.every(payload => payload.password === ''))
})


test('a queued save is rejected before reading when its login or backend changed', async () => {
  const original = { ...context }
  for (const field of ['token', 'baseApi', ...(queueSource.includes('SysKeys.tenantId') ? ['tenantId'] : [])]) {
    let release
    const blocked = new Promise(resolve => { release = resolve })
    const first = queueEntitySave('test:context:1', async () => { await blocked })
    let read = false
    const second = queueEntitySave('test:context:1', async () => { read = true })
    const firstRejected = assert.rejects(first, /已切换/)
    const secondRejected = assert.rejects(second, /已切换/)
    await Promise.resolve()
    context[field] = 'changed'
    release()
    await Promise.all([firstRejected, secondRejected])
    assert.equal(read, false)
    Object.assign(context, original)
  }
})

test('user detail finishing after a backend switch cannot send an update', async () => {
  const original = context.baseApi
  let writes = 0
  const save = makeUserSave({
    getUser: async () => {
      context.baseApi = '/other-backend'
      return { code: 200, data: { user: { userId: 88 }, data: { userId: 88 } } }
    },
    updateUser: async () => { writes++; return { code: 200 } },
  })
  await assert.rejects(save({ userId: 88 }, { nickName: 'draft' }), /已切换/)
  assert.equal(writes, 0)
  context.baseApi = original
})

test('user saves preserve actual error responses for persistent field errors', async () => {
  const incompleteSave = makeUserSave({ getUser: async () => ({ code: 200, data: null }), updateUser: async () => { throw new Error('must not update without detail') } })
  assert.equal(await incompleteSave({ userId: 89 }, { deptId: 7 }), false)
  let updateOptions
  const error = { code: 409, msg: '部门已被删除，请重新选择' }
  const save = makeUserSave({
    getUser: async (_id, options) => {
      assert.equal(options.returnErrorBody, true)
      return { code: 200, data: { user: { userId: 89 }, data: { userId: 89 } } }
    },
    updateUser: async (_payload, options) => { updateOptions = options; return error },
  })
  assert.equal(await save({ userId: 89 }, { deptId: 7 }), error)
  assert.equal(updateOptions.returnErrorBody, true)
  assert.equal(updateOptions.silent, true)
})

test('department failure keeps the chosen draft and error until retry succeeds or is cancelled', async () => {
  const source = userSource.match(/const deptDrafts = [\s\S]*?const saveUserDept = [\s\S]*?\n\}/)?.[0]
  let succeeds = false
  const ref = value => ({ value })
  const options = ref([{ value: 9, label: '部门九', rawLabel: '部门九', deptName: '部门九' }])
  const pending = source.includes('savingDeptIds.value') ? ref({}) : {}
  const bindings = {
    ref, saveUserField: async () => succeeds ? { code: 200 } : { code: 500, msg: 'connection failed' },
    savingDeptIds: pending, deptSaving: {}, deptSavingMap: {}, flatDeptOptions: options, deptSelectOptions: options,
    isProtectedUser: () => false, canEditUser: Object.assign(() => true, { value: true }), hasPermiOr: () => true,
    libs: { hasPermi: () => true, msgSuccess() {} }, ElMessage: { success() {} }, modal: { msgSuccess() {} },
  }
  const editor = new Function(...Object.keys(bindings), source + '; return { saveUserDept, discardUserDept, deptDrafts, deptErrors }')(...Object.values(bindings))
  const row = { userId: 24, deptId: 2, dept: { deptId: 2, deptName: '旧部门' } }
  await editor.saveUserDept(row, 9)
  assert.equal(row.deptId, 2)
  assert.equal(editor.deptDrafts.value[24], 9)
  assert.equal(editor.deptErrors.value[24], 'connection failed')
  succeeds = true
  await editor.saveUserDept(row, editor.deptDrafts.value[24])
  assert.equal(row.deptId, 9)
  assert.equal(row.dept.deptName, '部门九')
  assert.equal(Object.hasOwn(editor.deptDrafts.value, 24), false)
  assert.equal(Object.hasOwn(editor.deptErrors.value, 24), false)
  succeeds = false
  await editor.saveUserDept(row, 2)
  editor.discardUserDept(row)
  assert.equal(row.deptId, 9)
  assert.equal(Object.hasOwn(editor.deptDrafts.value, 24), false)
  assert.equal(Object.hasOwn(editor.deptErrors.value, 24), false)
})

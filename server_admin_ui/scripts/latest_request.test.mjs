import assert from 'node:assert/strict'
import { test } from 'node:test'

import { createLatestRequestRunner } from '../src/admin/libs/latest_request.js'

const createDeferred = () => {
  let resolve
  let reject
  const promise = new Promise((res, rej) => {
    resolve = res
    reject = rej
  })
  return { promise, resolve, reject }
}

const createListState = () => {
  const runner = createLatestRequestRunner()
  const state = {
    selectedDept: null,
    loading: false,
    rows: [],
    total: 0,
    selectedIds: [],
    error: '',
    signals: [],
  }

  const switchDept = (deptId, deferred) => {
    state.selectedDept = deptId
    state.selectedIds = []
    return runner.run(
      (signal) => {
        state.signals.push({ deptId, signal })
        return deferred.promise
      },
      {
        onStart: () => {
          state.loading = true
          state.error = ''
        },
        onSuccess: (res) => {
          state.rows = res.data.rows
          state.total = res.data.total
        },
        onError: () => {
          state.selectedIds = []
          state.rows = []
          state.total = 0
          state.error = '用户列表加载失败，未展示当前条件结果，请重试'
        },
        onFinish: () => {
          state.loading = false
        },
      },
    )
  }

  return { runner, state, switchDept }
}

test('rapid dept A -> B in-order response keeps loading until B finishes and ignores stale A', async () => {
  const { state, switchDept } = createListState()
  const reqA = createDeferred()
  const reqB = createDeferred()

  const pA = switchDept('deptA', reqA)
  const pB = switchDept('deptB', reqB)

  assert.equal(state.signals[0].signal.aborted, true, 'stale request A should be aborted when B starts')
  assert.equal(state.signals[1].signal.aborted, false)
  assert.equal(state.loading, true)

  // 甲先返回：不得覆盖列表，也不得提前解除 loading
  reqA.resolve({ data: { rows: [{ userId: 1, dept: 'A' }], total: 1 } })
  const resA = await pA
  assert.equal(resA.stale, true)
  assert.equal(state.loading, true)
  assert.deepEqual(state.rows, [])
  assert.equal(state.total, 0)

  // 乙后返回：正常更新并结束 loading
  reqB.resolve({ data: { rows: [{ userId: 2, dept: 'B' }], total: 1 } })
  const resB = await pB
  assert.equal(resB.stale, false)
  assert.equal(resB.ok, true)
  assert.equal(state.loading, false)
  assert.equal(state.selectedDept, 'deptB')
  assert.deepEqual(state.rows, [{ userId: 2, dept: 'B' }])
  assert.equal(state.total, 1)
  assert.equal(state.error, '')
})

test('rapid dept A -> B reverse-order response does not let late A overwrite B', async () => {
  const { state, switchDept } = createListState()
  const reqA = createDeferred()
  const reqB = createDeferred()

  const pA = switchDept('deptA', reqA)
  const pB = switchDept('deptB', reqB)

  // 乙先返回
  reqB.resolve({ data: { rows: [{ userId: 20, dept: 'B' }], total: 1 } })
  await pB
  assert.equal(state.loading, false)
  assert.deepEqual(state.rows, [{ userId: 20, dept: 'B' }])
  assert.equal(state.total, 1)

  // 甲后返回：必须被丢弃，不能把表格改回甲
  reqA.resolve({ data: { rows: [{ userId: 10, dept: 'A' }], total: 99 } })
  const resA = await pA
  assert.equal(resA.stale, true)
  assert.equal(state.selectedDept, 'deptB')
  assert.deepEqual(state.rows, [{ userId: 20, dept: 'B' }])
  assert.equal(state.total, 1)
  assert.equal(state.loading, false)
})

test('switching from loaded dept A to failing dept B clears stale rows and shows error', async () => {
  const { state, switchDept } = createListState()
  const reqA = createDeferred()
  const pA = switchDept('deptA', reqA)
  reqA.resolve({ data: { rows: [{ userId: 1, dept: 'A' }], total: 1 } })
  await pA
  state.selectedIds = [1]

  // 切到乙，乙失败（request.js 返回 null 或抛错）
  const reqB = createDeferred()
  const pB = switchDept('deptB', reqB)
  reqB.resolve(null)
  const resB = await pB

  assert.equal(resB.stale, false)
  assert.equal(resB.ok, false)
  assert.equal(state.selectedDept, 'deptB')
  assert.equal(state.loading, false)
  assert.deepEqual(state.rows, [])
  assert.equal(state.total, 0)
  assert.deepEqual(state.selectedIds, [])
  assert.ok(state.error.includes('加载失败'))
})

test('stale request A failing after B succeeds does not clear B rows or set error', async () => {
  const { state, switchDept } = createListState()
  const reqA = createDeferred()
  const reqB = createDeferred()

  const pA = switchDept('deptA', reqA)
  const pB = switchDept('deptB', reqB)

  reqB.resolve({ data: { rows: [{ userId: 2, dept: 'B' }], total: 1 } })
  await pB

  reqA.reject(new Error('network error from stale A'))
  const resA = await pA
  assert.equal(resA.stale, true)
  assert.deepEqual(state.rows, [{ userId: 2, dept: 'B' }])
  assert.equal(state.total, 1)
  assert.equal(state.error, '')
  assert.equal(state.loading, false)
})

test('cancel suppresses in-flight response on unmount', async () => {
  const { runner, state, switchDept } = createListState()
  const req = createDeferred()
  const p = switchDept('deptA', req)
  runner.cancel()
  assert.equal(state.signals[0].signal.aborted, true)
  req.resolve({ data: { rows: [{ userId: 1 }], total: 1 } })
  const res = await p
  assert.equal(res.stale, true)
  assert.deepEqual(state.rows, [])
})

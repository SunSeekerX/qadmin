import assert from 'node:assert/strict'
import { test } from 'node:test'

import { resolveSortColumn, sortTableRows } from '../src/admin/libs/virtual_table_model.js'

test('resolveSortColumn isolates multiple sortable columns without prop and ignores selection/non-sortable columns', () => {
  const columns = [
    { id: 'virtual-column-1', type: 'selection', property: undefined, sortable: false },
    { id: 'virtual-column-2', type: 'expand', property: undefined, sortable: false },
    {
      id: 'virtual-column-4',
      label: '名称/ID',
      property: undefined,
      sortable: true,
      sortMethod: (a, b) => a.id - b.id,
    },
    {
      id: 'virtual-column-5',
      label: '入站协议',
      property: undefined,
      sortable: true,
      sortMethod: (a, b) => a.type.localeCompare(b.type),
    },
    { id: 'virtual-column-6', label: '状态', property: 'isActive', sortable: true },
  ]
  const rows = [
    { id: 2, type: 'openai', isActive: 1 },
    { id: 1, type: 'claude', isActive: 0 },
    { id: 3, type: 'anthropic', isActive: 1 },
  ]

  const col4 = resolveSortColumn(columns, { columnId: 'virtual-column-4', prop: undefined, order: 'ascending' })
  assert.equal(col4?.id, 'virtual-column-4')
  assert.deepEqual(
    sortTableRows(rows, col4, 'ascending', (r, k) => r[k]).map((r) => r.id),
    [1, 2, 3],
  )

  const col5 = resolveSortColumn(columns, { columnId: 'virtual-column-5', prop: undefined, order: 'ascending' })
  assert.equal(col5?.id, 'virtual-column-5')
  assert.deepEqual(
    sortTableRows(rows, col5, 'ascending', (r, k) => r[k]).map((r) => r.type),
    ['anthropic', 'claude', 'openai'],
  )

  assert.equal(resolveSortColumn(columns, { columnId: null, prop: undefined, order: 'ascending' }), undefined)
  assert.equal(resolveSortColumn(columns, { columnId: 'virtual-column-4', prop: undefined, order: null }), undefined)

  const col6 = resolveSortColumn(columns, { columnId: null, prop: 'isActive', order: 'descending' })
  assert.equal(col6?.id, 'virtual-column-6')
})

test('resolveSortColumn preserves custom server-side sortable columns for header highlight', () => {
  const columns = [
    { id: 'col-1', property: 'createdAt', sortable: 'custom' },
    { id: 'col-2', property: 'amount', sortable: 'custom' },
  ]
  assert.equal(resolveSortColumn(columns, { columnId: null, prop: 'createdAt', order: 'descending' })?.id, 'col-1')
  assert.equal(resolveSortColumn(columns, { columnId: 'col-2', prop: 'amount', order: 'ascending' })?.id, 'col-2')
})

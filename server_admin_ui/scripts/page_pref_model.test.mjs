import assert from 'node:assert/strict'
import { test } from 'node:test'

import {
  DEFAULT_PAGE_SIZES,
  MAX_PAGE_SIZE,
  normalizePageSizes,
  reconcilePaginationPrefs,
  resolveSupportedPageSize,
} from '../src/admin/libs/page_pref_model.js'

test('pagination contract includes 1000 tier and rejects sizes above MAX_PAGE_SIZE', () => {
  assert.equal(MAX_PAGE_SIZE, 1000)
  assert.ok(DEFAULT_PAGE_SIZES.includes(1000))
  assert.deepEqual(normalizePageSizes([10, 20, 500, 1000]), [10, 20, 500, 1000])
  assert.deepEqual(normalizePageSizes([10, 20, 500, 2000, 0, -1, 500]), [10, 20, 500])
  assert.deepEqual(normalizePageSizes([0, -5, 9999]), DEFAULT_PAGE_SIZES)
})

test('resolveSupportedPageSize keeps 1000/500 tiers and explicitly corrects out-of-range prefs', () => {
  assert.equal(resolveSupportedPageSize(1000, DEFAULT_PAGE_SIZES, 10), 1000)
  assert.equal(resolveSupportedPageSize(500, DEFAULT_PAGE_SIZES, 10), 500)
  assert.equal(resolveSupportedPageSize(2000, DEFAULT_PAGE_SIZES, 10), 1000)
  assert.equal(resolveSupportedPageSize(1000, [10, 20, 50, 500], 10), 500)
  assert.equal(resolveSupportedPageSize(750, DEFAULT_PAGE_SIZES, 10), 500)
  assert.equal(resolveSupportedPageSize(0, DEFAULT_PAGE_SIZES, 20), 20)
})

test('reconcilePaginationPrefs reports explicit corrections when stored preferences exceed supported range', () => {
  const { normalized, corrections } = reconcilePaginationPrefs(
    {
      'system:user': 1000,
      'system:over': 2000,
      'system:between': 750,
      'system:bad': 0,
    },
    [10, 20, 50, 500],
  )

  assert.deepEqual(normalized, {
    'system:user': 500,
    'system:over': 500,
    'system:between': 500,
  })
  assert.deepEqual(corrections, [
    { key: 'system:user', previous: 1000, size: 500 },
    { key: 'system:over', previous: 2000, size: 500 },
    { key: 'system:between', previous: 750, size: 500 },
  ])
})

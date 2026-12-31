import assert from 'node:assert/strict'
import { jest, test } from '@jest/globals'

jest.mock('@nestjs-modules/ioredis', () => ({
  InjectRedis: () => () => undefined,
}))
jest.mock('src/common/env', () => ({
  env: { tokenPeriod: 86400, bizTimezone: 'Asia/Shanghai', isDev: true },
  bizDateRangeWhere: () => undefined,
}))

import { MAX_PAGE_SIZE, PaginationPipe } from './pipes'
import { normalizePaginationMap, parsePageSizes, SysUiPrefService } from '../modules/system/sys_ui_pref.service'
import { SysConfig, SysUser } from '../modules/system/system.entities'

test('two first saves serialize on the user even before a preference exists', async () => {
  let row: { id: number; pagination: string } | undefined
  let tail = Promise.resolve()
  const manager = {
    async transaction(work: (tx: unknown) => Promise<unknown>) {
      let release: (() => void) | undefined
      const owner = {
        async findOneOrFail(options: object) {
          assert.deepEqual(options, { select: { userId: true }, where: { userId: 5 }, lock: { mode: 'pessimistic_write' } })
          const previous = tail
          tail = new Promise<void>((resolve) => { release = resolve })
          await previous
          return { userId: 5 }
        },
      }
      const pref = {
        async findOne() { return row },
        async insert(data: { pagination: string }) {
          assert.equal(row, undefined, 'duplicate insert for the same user')
          row = { id: 1, pagination: data.pagination }
        },
        async update(_where: object, data: { pagination: string }) { row = { id: 1, pagination: data.pagination } },
      }
      try {
        return await work({ getRepository: (entity: unknown) => entity === SysUser ? owner : pref })
      } finally {
        release?.()
      }
    },
  }
  const service = new SysUiPrefService({ manager } as never)
  await Promise.all([service.setPagination(5, 'users', 100), service.setPagination(5, 'notices', 50)])
  assert.deepEqual(JSON.parse(row!.pagination), { users: 100, notices: 50 })
})

test('pagination correction survives tier expansion and retains other positions', async () => {
  const row = { id: 1, pagination: '{"user":1000,"notice":10}' }
  let writes = 0
  let configValue = '[10,500]'
  let locked = false
  const config = {
    async findOneBy() {
      assert.ok(locked, 'must resolve tiers after acquiring the preference lock')
      locked = false
      return { configValue }
    },
  }
  const repo = {
    findOne: async (options: any) => {
      locked = true
      assert.deepEqual(options, { where: { userId: 5 }, lock: { mode: 'pessimistic_write' } })
      return { ...row }
    },
    update: async (_where: object, data: { pagination: string }) => {
      row.pagination = data.pagination
      writes++
    },
  }
  const service = new SysUiPrefService({
    manager: { transaction: (work: any) => work({ getRepository: (entity: unknown) => entity === SysConfig ? config : repo }) },
  } as never)
  assert.deepEqual(await service.getPagination(5), { pageSizes: [10, 500], pagination: { user: 500, notice: 10 } })
  assert.deepEqual(JSON.parse(row.pagination), { user: 500, notice: 10 })
  configValue = '[10,500,1000]'
  assert.deepEqual((await service.getPagination(5)).pagination, { user: 500, notice: 10 })
  row.pagination = '{"user":1000,"notice":10}'
  assert.equal((await service.getPagination(5)).pagination.user, 1000)
  assert.equal(writes, 1)
})

test('PaginationPipe supports 1000 and 500 tiers across 501/1000/1200 records without gaps or duplicates', () => {
  const pipe = new PaginationPipe()

  const collectPages = (total: number, pageSize: number) => {
    const ids = Array.from({ length: total }, (_, idx) => idx + 1)
    const pages: number[][] = []
    const pageCount = Math.ceil(total / pageSize)
    for (let pageNum = 1; pageNum <= pageCount; pageNum++) {
      const dto = pipe.transform({ pageNum, pageSize })
      pages.push(ids.slice(dto.skip, dto.skip + dto.take))
    }
    return pages
  }

  for (const [total, expectedCounts] of [
    [501, [501]],
    [1000, [1000]],
    [1200, [1000, 200]],
  ] as const) {
    const pages = collectPages(total, 1000)
    assert.deepEqual(pages.map((p) => p.length), expectedCounts)
    const unique = new Set(pages.flat())
    assert.equal(unique.size, total)
  }

  const pages500 = collectPages(1200, 500)
  assert.deepEqual(pages500.map((p) => p.length), [500, 500, 200])
  assert.equal(new Set(pages500.flat()).size, 1200)

  // 超上限请求显式限制为 MAX_PAGE_SIZE (1000)，且 offset 与 take 同源一致
  const clamped = pipe.transform({ pageNum: 2, pageSize: 2000 })
  assert.equal(clamped.pageSize, MAX_PAGE_SIZE)
  assert.equal(clamped.take, 1000)
  assert.equal(clamped.skip, 1000)

  // 省略 pageSize 保持 take=0（不限条数，兼容导出/全量下拉）
  const unlimited = pipe.transform({})
  assert.equal(unlimited.skip, 0)
  assert.equal(unlimited.take, 0)
})

test('parsePageSizes and normalizePaginationMap enforce 1..=1000 contract and correct out-of-range prefs', () => {
  assert.deepEqual(parsePageSizes('[10,20,30,50,100,200,300,500,1000]'), [10, 20, 30, 50, 100, 200, 300, 500, 1000])
  assert.equal(parsePageSizes('[10,20,2000]'), null)
  assert.equal(parsePageSizes('[0,10]'), null)

  const raw = {
    'system:user': 1000,
    'over:limit': 2000,
    'between:tiers': 750,
    'bad:zero': 0,
    'bad:neg': -5,
  }
  assert.deepEqual(normalizePaginationMap(raw, null), {
    'system:user': 1000,
    'over:limit': 1000,
    'between:tiers': 500,
  })
  assert.deepEqual(normalizePaginationMap(raw, [10, 20, 50, 500]), {
    'system:user': 500,
    'over:limit': 500,
    'between:tiers': 500,
  })
})

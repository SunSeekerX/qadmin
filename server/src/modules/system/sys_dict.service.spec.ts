import assert from 'node:assert/strict'
import { jest, test } from '@jest/globals'

jest.mock('@nestjs-modules/ioredis', () => ({
  InjectRedis: () => () => undefined,
}))
jest.mock('src/common/env', () => ({
  env: { tokenPeriod: 86400, bizTimezone: 'Asia/Shanghai', isDev: true },
  bizDateRangeWhere: () => undefined,
}))

import { SysKeys, SysRedisKeyTTL } from 'src/modules/sys_redis_keys'
import { DictService } from './sys_dict.service'
import { SysDictType } from './system.entities'

type FakeDictType = { dictId: number; dictName: string; dictType: string; status: string }
type FakeDictData = { dictCode: number; dictTypeId: number; dictLabel: string; dictValue: string; dictSort: number; status: string }

const createDictFixture = () => {
  const dictTypes: FakeDictType[] = [
    { dictId: 1, dictName: '通知类型', dictType: 'sys_notice_type', status: '0' },
    { dictId: 2, dictName: '无关字典', dictType: 'other_type', status: '0' },
    { dictId: 3, dictName: '目标字典', dictType: 'target_type', status: '0' },
  ]
  const dictData: FakeDictData[] = [
    { dictCode: 10, dictTypeId: 1, dictLabel: '通知', dictValue: '1', dictSort: 1, status: '0' },
    { dictCode: 11, dictTypeId: 1, dictLabel: '公告', dictValue: '2', dictSort: 2, status: '0' },
    { dictCode: 20, dictTypeId: 2, dictLabel: '保留项', dictValue: 'x', dictSort: 1, status: '0' },
  ]

  const store = new Map<string, { value: string; ttl?: number }>()
  const setCalls: Array<{ key: string; mode?: string; ttl?: number }> = []
  const delCalls: string[][] = []
  let dbReadCount = 0

  let version = 0
  const redis = {
    get: async (key: string) => key === SysKeys.dictVersion ? String(version) : store.get(key)?.value ?? null,
    eval: async (script: string, count: number, versionKey: string, ...args: string[]) => {
      assert.equal(versionKey, 'qadmin:sys:dict_version')
      if (count === 1 && args[0] === 'read') return String(version)
      if (args[count - 1] === 'invalidate') {
        version++
        return redis.del(...args.slice(0, count - 1))
      }
      const [key, expected, json, ttl] = args
      if (expected !== String(version)) return 0
      return redis.set(key, json, 'EX', Number(ttl))
    },
    set: async (key: string, value: string, mode?: string, ttl?: number) => {
      setCalls.push({ key, mode, ttl })
      store.set(key, { value, ttl })
      return 'OK'
    },
    del: async (...keys: string[]) => {
      delCalls.push(keys)
      let n = 0
      for (const k of keys) {
        if (store.delete(k)) n++
      }
      return n
    },
    scanStream: () =>
      (async function* () {
        yield Array.from(store.keys()).filter((k) => k.startsWith('qadmin:sys:dict:'))
      })(),
  }

  const dictTypeRepo = {
    findOne: async ({ where }: any) =>
      dictTypes.find((t) => {
        if (typeof where.dictId === 'number' && t.dictId !== where.dictId) return false
        if (where.dictType && t.dictType !== where.dictType) return false
        if (where.dictId && typeof where.dictId === 'object' && 'value' in where.dictId) {
          if (t.dictId === where.dictId.value) return false
        }
        return true
      }) ?? null,
    findOneBy: async ({ dictId }: any) => dictTypes.find((t) => t.dictId === Number(dictId)) ?? null,
    find: async ({ where }: any) => {
      const ids: number[] = (where?.dictId?.value ?? where?.dictId?._value ?? []).map(Number)
      return dictTypes.filter((t) => ids.includes(t.dictId))
    },
    save: async (dto: any) => {
      if (dto.dictId) {
        const target = dictTypes.find((t) => t.dictId === dto.dictId)
        if (target) Object.assign(target, dto)
        return target
      }
      const created = { dictId: dictTypes.length + 100, status: '0', ...dto }
      dictTypes.push(created)
      return created
    },
    delete: async (ids: Array<string | number>) => {
      const set = new Set(ids.map(Number))
      for (let i = dictTypes.length - 1; i >= 0; i--) {
        if (set.has(dictTypes[i].dictId)) dictTypes.splice(i, 1)
      }
      return { affected: set.size }
    },
  }

  const dictDataRepo = {
    findOne: async ({ where, lock }: any) => {
      assert.equal(lock.mode, 'pessimistic_write')
      return dictData.find((d) => d.dictCode === Number(where.dictCode)) ?? null
    },
    findOneBy: async ({ dictCode }: any) => dictData.find((d) => d.dictCode === Number(dictCode)) ?? null,
    count: async ({ where }: any) => dictData.filter((d) => d.dictTypeId === where.dictTypeId).length,
    save: async (entity: any) => {
      if (entity.dictCode) {
        const target = dictData.find((d) => d.dictCode === Number(entity.dictCode))
        if (target) Object.assign(target, entity)
        return target
      }
      const created = { dictCode: dictData.length + 100, status: '0', dictSort: 0, ...entity }
      dictData.push(created)
      return created
    },
    delete: async (ids: Array<number | string>) => {
      const set = new Set(ids.map(Number))
      for (let i = dictData.length - 1; i >= 0; i--) {
        if (set.has(dictData[i].dictCode)) dictData.splice(i, 1)
      }
      return { affected: set.size }
    },
    createQueryBuilder: () => {
      let filterDictType: string | undefined
      let filterDictValue: string | undefined
      let excludeDictCode: number | undefined
      let filterIds: number[] | undefined
      let onlyEnabled = false
      const qb: any = {
        innerJoin: (_table: string, _alias: string, _cond: string, params?: any) => {
          if (params?.dictType) filterDictType = params.dictType
          return qb
        },
        select: () => qb,
        setLock: (mode: string) => {
          assert.equal(mode, 'pessimistic_write')
          return qb
        },
        where: (cond: any, params?: any) => {
          if (typeof cond === 'string' && cond.includes('dictData.status = 0')) onlyEnabled = true
          if (typeof cond === 'object' && cond?.dictValue) filterDictValue = cond.dictValue
          if (params?.ids) filterIds = params.ids.map(Number)
          return qb
        },
        andWhere: (cond: any) => {
          if (cond?.dictCode && typeof cond.dictCode === 'object' && 'value' in cond.dictCode) {
            excludeDictCode = Number(cond.dictCode.value)
          }
          return qb
        },
        orderBy: () => qb,
        getMany: async () => {
          dbReadCount++
          const dt = dictTypes.find((t) => t.dictType === filterDictType && (!onlyEnabled || t.status === '0'))
          if (!dt) return []
          return dictData
            .filter((d) => d.dictTypeId === dt.dictId && (!onlyEnabled || d.status === '0'))
            .sort((a, b) => a.dictSort - b.dictSort)
            .map((d) => ({ ...d }))
        },
        getOne: async () => {
          const dt = dictTypes.find((t) => t.dictType === filterDictType)
          if (!dt) return null
          return (
            dictData.find(
              (d) =>
                d.dictTypeId === dt.dictId &&
                d.dictValue === filterDictValue &&
                (excludeDictCode == null || d.dictCode !== excludeDictCode),
            ) ?? null
          )
        },
        getRawMany: async () => {
          const ids = new Set(filterIds ?? [])
          const names = new Set<string>()
          for (const d of dictData) {
            if (!ids.has(d.dictCode)) continue
            const dt = dictTypes.find((t) => t.dictId === d.dictTypeId)
            if (dt) names.add(dt.dictType)
          }
          return Array.from(names).map((dictType) => ({ dictType }))
        },
      }
      return qb
    },
  }

  const manager = {
    transaction: (work: (tx: unknown) => Promise<unknown>) =>
      work({ getRepository: (entity: unknown) => entity === SysDictType ? dictTypeRepo : dictDataRepo }),
  }
  Object.assign(dictTypeRepo, { manager })
  Object.assign(dictDataRepo, { manager })
  const service = new DictService(dictTypeRepo as never, dictDataRepo as never, redis as never)
  return { service, store, setCalls, delCalls, dictDataRepo, getDbReadCount: () => dbReadCount }
}

test('a delete checks references after waiting for the type lock', async () => {
  const events: string[] = []
  const query = {
    where() { return this },
    orderBy() { return this },
    select() { return this },
    setLock(mode: string) { events.push(mode); return this },
    async getMany() { events.push('locked'); return [{ dictId: 9, dictType: 'kind' }] },
    async getRawMany() { events.push('check'); return [{ id: 9 }] },
  }
  const manager = {
    transaction: (work: (tx: unknown) => Promise<unknown>) =>
      work({ getRepository: () => ({ createQueryBuilder: () => query }) }),
  }
  const service = new DictService({ manager } as never, {} as never, {} as never)
  await assert.rejects(() => service.deleteByDictIdArr(['9']), /存在字典值/)
  assert.deepEqual(events, ['pessimistic_write', 'locked', 'check'])
})

test('a queued move invalidates the actual intermediate dictionary acquired under lock', async () => {
  const { service, store, dictDataRepo } = createDictFixture()
  const lockedRead = dictDataRepo.findOne
  dictDataRepo.findOne = async (options) => {
    await dictDataRepo.save({ dictCode: 10, dictTypeId: 2 })
    await service.getDictDataByDictType('other_type')
    assert.ok(store.has(SysKeys.dict('other_type')))
    return lockedRead(options)
  }
  await service.addOrUpdateDictData({ dictCode: 10, dictType: 'target_type', dictValue: '1' } as never)
  assert.equal(store.has(SysKeys.dict('other_type')), false)
  assert.deepEqual((await service.getDictDataByDictType('other_type')).map((row) => row.dictValue), ['x'])
})

test('late cold read cannot repopulate a dictionary invalidated by another writer', async () => {
  assert.equal(SysKeys.dict('Sys_Notice_Type '), SysKeys.dict('sys_notice_type'))
  const { service, store, dictDataRepo } = createDictFixture()
  const createQuery = dictDataRepo.createQueryBuilder
  dictDataRepo.createQueryBuilder = () => {
    const qb = createQuery()
    const getMany = qb.getMany
    qb.getMany = async () => {
      const snapshot = await getMany()
      await service.deleteDictDataByids([10])
      return snapshot
    }
    return qb
  }
  assert.equal((await service.getDictDataByDictType('sys_notice_type')).length, 2)
  assert.equal(store.has(SysKeys.dict('sys_notice_type')), false)
  dictDataRepo.createQueryBuilder = createQuery
  assert.equal((await service.getDictDataByDictType('sys_notice_type')).length, 1)
})

test('DictService backfills with 24h TTL on miss, does not rewrite on hit, and invalidates on mutations', async () => {
  const { service, store, setCalls, getDbReadCount } = createDictFixture()

  // 1. 冷读回填一次且带 24h TTL
  const initial = await service.getDictDataByDictType('sys_notice_type')
  assert.equal(initial.length, 2)
  assert.equal(getDbReadCount(), 1)
  assert.equal(setCalls.length, 1)
  assert.deepEqual(setCalls[0], {
    key: SysKeys.dict('sys_notice_type'),
    mode: 'EX',
    ttl: SysRedisKeyTTL.DICT_CACHE,
  })

  // 预热无关类型
  await service.getDictDataByDictType('other_type')
  assert.equal(store.has(SysKeys.dict('other_type')), true)

  // 2. 热读命中缓存：不查 DB、不再写入 Redis
  const hit = await service.getDictDataByDictType('sys_notice_type')
  assert.equal(hit.length, 2)
  assert.equal(getDbReadCount(), 2) // 1(sys_notice_type) + 1(other_type)
  assert.equal(setCalls.length, 2)

  // 3. 修改标签与停用项后，无需手动刷新即可读到新值，且不影响其他字典缓存
  await service.addOrUpdateDictData({
    dictCode: 10,
    dictType: 'sys_notice_type',
    dictLabel: '紧急通知',
    dictValue: '1',
    dictSort: 1,
    status: '0',
  } as any)
  assert.equal(store.has(SysKeys.dict('sys_notice_type')), false)
  assert.equal(store.has(SysKeys.dict('other_type')), true)

  const afterRenameLabel = await service.getDictDataByDictType('sys_notice_type')
  assert.equal(afterRenameLabel[0].dictLabel, '紧急通知')

  // 停用其中一项
  await service.addOrUpdateDictData({
    dictCode: 11,
    dictType: 'sys_notice_type',
    dictLabel: '公告',
    dictValue: '2',
    dictSort: 2,
    status: '1',
  } as any)
  const afterDisable = await service.getDictDataByDictType('sys_notice_type')
  assert.deepEqual(afterDisable.map((item) => item.dictValue), ['1'])

  // 4. 删除字典项失效对应类型
  await service.deleteDictDataByids([10])
  assert.equal(store.has(SysKeys.dict('sys_notice_type')), false)
  const afterDelete = await service.getDictDataByDictType('sys_notice_type')
  assert.deepEqual(afterDelete, [])

  // 5. 字典类型改名同时失效旧名称与新名称缓存
  store.set(SysKeys.dict('sys_notice_type'), { value: '[{"old":true}]', ttl: 86400 })
  store.set(SysKeys.dict('sys_notice_kind'), { value: '[]', ttl: 86400 })
  await service.addOrUpdateType({
    dictId: 1,
    dictName: '通知分类',
    dictType: 'sys_notice_kind',
    status: '0',
  } as any)
  assert.equal(store.has(SysKeys.dict('sys_notice_type')), false)
  assert.equal(store.has(SysKeys.dict('sys_notice_kind')), false)

  // 6. 手动刷新缓存保持可用
  await service.refreshCache()
  assert.equal(store.size, 0)
})

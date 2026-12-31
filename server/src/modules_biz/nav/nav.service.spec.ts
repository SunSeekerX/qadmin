import assert from 'node:assert/strict'
import { NotFoundException } from '@nestjs/common'
import { test } from '@jest/globals'

import { Category, Website } from './nav.entities'
import { NavService } from './nav.service'

type CategoryRow = { id: number; name: string }
type WebsiteRow = { id: number; categoryId: number; name: string }

const extractInValues = (cond: any): number[] => {
  if (typeof cond === 'number') return [cond]
  if (Array.isArray(cond)) return cond
  if (cond && Array.isArray(cond.value)) return cond.value
  if (cond && Array.isArray(cond._value)) return cond._value
  return []
}

const createNavFixture = (failCategoryDelete = false) => {
  let categories: CategoryRow[] = [
    { id: 1, name: '开发文档' },
    { id: 2, name: '设计资源' },
  ]
  let websites: WebsiteRow[] = [
    { id: 101, categoryId: 1, name: 'MDN' },
    { id: 102, categoryId: 1, name: 'Rust Docs' },
    { id: 201, categoryId: 2, name: 'Figma' },
  ]
  const outerCalls: string[] = []

  const outerCategoryRepo = {
    delete: async () => {
      outerCalls.push('outerCategoryRepo.delete')
      throw new Error('must not bypass transaction')
    },
  }
  const outerWebsiteRepo = {
    delete: async () => {
      outerCalls.push('outerWebsiteRepo.delete')
      throw new Error('must not bypass transaction')
    },
  }

  const dataSource = {
    transaction: async <T>(work: (manager: any) => Promise<T>): Promise<T> => {
      // 事务快照：回调抛错即整体回滚，模拟数据库事务原子性
      const draftCategories = categories.map((c) => ({ ...c }))
      const draftWebsites = websites.map((w) => ({ ...w }))

      const txCategoryRepo = {
        createQueryBuilder: () => {
          let ids: number[] = []
          const builder = {
            select: () => builder,
            where: (where: any) => { ids = extractInValues(where.id); return builder },
            orderBy: () => builder,
            setLock: (mode: string) => { assert.equal(mode, 'pessimistic_write'); return builder },
            getMany: async () => draftCategories.filter((c) => ids.includes(c.id)),
          }
          return builder
        },
        delete: async (criteria: any) => {
          if (failCategoryDelete) {
            throw new Error('simulated category delete failure')
          }
          const ids = extractInValues(criteria?.id ?? criteria)
          const before = draftCategories.length
          for (let i = draftCategories.length - 1; i >= 0; i--) {
            if (ids.includes(draftCategories[i].id)) draftCategories.splice(i, 1)
          }
          return { affected: before - draftCategories.length }
        },
      }
      const txWebsiteRepo = {
        delete: async (criteria: any) => {
          const catIds = extractInValues(criteria?.categoryId)
          const before = draftWebsites.length
          for (let i = draftWebsites.length - 1; i >= 0; i--) {
            if (catIds.includes(draftWebsites[i].categoryId)) draftWebsites.splice(i, 1)
          }
          return { affected: before - draftWebsites.length }
        },
      }
      const manager = {
        getRepository: (entity: unknown) => {
          if (entity === Category) return txCategoryRepo
          if (entity === Website) return txWebsiteRepo
          throw new Error('unexpected entity')
        },
      }

      const result = await work(manager)
      categories = draftCategories
      websites = draftWebsites
      return result
    },
  }

  const service = new NavService(outerCategoryRepo as never, outerWebsiteRepo as never, dataSource as never)
  return {
    service,
    getCategories: () => categories,
    getWebsites: () => websites,
    outerCalls,
  }
}

test('website creation waiting for category deletion must recheck the locked parent', async () => {
  let exists = true
  let release: () => void
  const unlocked = new Promise<void>((resolve) => { release = resolve })
  let locked: () => void
  const deleting = new Promise<void>((resolve) => { locked = resolve })
  let writers = 0
  let inserted = false
  const dataSource = {
    transaction: async (work: any) => {
      const deletingParent = writers++ === 0
      const builder = {
        select: () => builder,
        where: () => builder,
        orderBy: () => builder,
        setLock: (mode: string) => { assert.equal(mode, 'pessimistic_write'); return builder },
        getMany: async () => {
          if (deletingParent) locked()
          else await unlocked
          return exists ? [{ id: 1 }] : []
        },
      }
      const category = { createQueryBuilder: () => builder, delete: () => { exists = false; return { affected: 1 } } }
      const website = { delete: () => ({}), create: () => ({}), save: () => { inserted = true } }
      const result = await work({ getRepository: (type: unknown) => type === Category ? category : website })
      if (deletingParent) release()
      return result
    },
  }
  const service = new NavService({} as never, {} as never, dataSource as never)
  const remove = service.deleteCategoryByIds([1])
  await deleting
  const create = service.createWebsite({ categoryId: 1, name: 'Docs', url: 'https://example.invalid' })
  await Promise.all([remove, assert.rejects(create, NotFoundException)])
  assert.equal(inserted, false)
})

test('NavService deleteCategoryByIds rolls back deleted websites when category deletion fails', async () => {
  const fixture = createNavFixture(true)
  await assert.rejects(() => fixture.service.deleteCategoryByIds([1]), /simulated category delete failure/)
  assert.deepEqual(fixture.outerCalls, [])
  assert.deepEqual(fixture.getCategories().map((c) => c.id), [1, 2])
  assert.deepEqual(fixture.getWebsites().map((w) => w.id), [101, 102, 201])
})

test('NavService deleteCategory rolls back deleted websites when category deletion fails', async () => {
  const fixture = createNavFixture(true)
  await assert.rejects(() => fixture.service.deleteCategory(1), /simulated category delete failure/)
  assert.deepEqual(fixture.outerCalls, [])
  assert.deepEqual(fixture.getCategories().map((c) => c.id), [1, 2])
  assert.deepEqual(fixture.getWebsites().map((w) => w.id), [101, 102, 201])
})

test('NavService single and batch delete commit atomically and only remove selected categories and their websites', async () => {
  const batchFixture = createNavFixture(false)
  assert.deepEqual(await batchFixture.service.deleteCategoryByIds([1]), { success: true })
  assert.deepEqual(batchFixture.outerCalls, [])
  assert.deepEqual(batchFixture.getCategories().map((c) => c.id), [2])
  assert.deepEqual(batchFixture.getWebsites().map((w) => w.id), [201])

  const singleFixture = createNavFixture(false)
  assert.deepEqual(await singleFixture.service.deleteCategory(2), { success: true })
  assert.deepEqual(singleFixture.outerCalls, [])
  assert.deepEqual(singleFixture.getCategories().map((c) => c.id), [1])
  assert.deepEqual(singleFixture.getWebsites().map((w) => w.id), [101, 102])

  await assert.rejects(() => singleFixture.service.deleteCategory(999), NotFoundException)
})

jest.mock('@nestjs-modules/ioredis', () => ({
  InjectRedis: () => () => undefined,
}))
jest.mock('src/common/env', () => ({
  env: { adminSessionIdlePeriod: 604800, bizTimezone: 'Asia/Shanghai', isDev: true, httpLogMode: 'full' },
  bizDateRangeWhere: () => undefined,
}))

import { filterEnabledMenuPermissions, MenuPermNode } from './sys_menu.service'

describe('filterEnabledMenuPermissions (disabled node & ancestor RBAC regression)', () => {
  it('excludes permissions from disabled leaf nodes AND nodes under disabled ancestors', () => {
    const menus: MenuPermNode[] = [
      // 停用目录 10 -> 启用菜单 11 -> 启用按钮 12（不得泄漏）
      { menuId: 10, parentId: null, status: '1', perms: null },
      { menuId: 11, parentId: 10, status: '0', perms: 'sys:dir:view' },
      { menuId: 12, parentId: 11, status: '0', perms: 'sys:user:remove' },
      // 启用目录 20 -> 启用菜单 21 -> 停用按钮 22（不得泄漏）+ 启用按钮 23（允许）
      { menuId: 20, parentId: null, status: '0', perms: null },
      { menuId: 21, parentId: 20, status: '0', perms: 'sys:post:list' },
      { menuId: 22, parentId: 21, status: '1', perms: 'sys:post:remove' },
      { menuId: 23, parentId: 21, status: '0', perms: 'sys:post:add' },
      // 重复权限去重
      { menuId: 24, parentId: 21, status: '0', perms: 'sys:post:add' },
    ]
    expect(filterEnabledMenuPermissions(menus).sort()).toEqual(['sys:post:add', 'sys:post:list'])
  })

  it('satisfies disabled-ancestor property across 200 deterministic random trees', () => {
    let seed = 20270101
    const nextRand = () => {
      seed = (seed * 1664525 + 1013904223) >>> 0
      return seed
    }

    for (let trial = 0; trial < 200; trial++) {
      const n = 5 + (nextRand() % 40)
      const menus: MenuPermNode[] = []
      const parentOf = new Map<number, number | null>()
      const statusOf = new Map<number, string>()

      for (let id = 1; id <= n; id++) {
        const pid = id > 1 && nextRand() % 4 !== 0 ? 1 + (nextRand() % (id - 1)) : null
        const status = nextRand() % 4 === 0 ? '1' : '0'
        const perms = nextRand() % 2 === 0 ? `perm:t${trial}:m${id}` : null
        parentOf.set(id, pid)
        statusOf.set(id, status)
        menus.push({ menuId: id, parentId: pid, status, perms })
      }

      const got = new Set(filterEnabledMenuPermissions(menus))
      for (const m of menus) {
        if (!m.perms) continue
        let disabled = false
        let cur: number | null = m.menuId
        while (cur !== null) {
          if (statusOf.get(cur) !== '0') {
            disabled = true
            break
          }
          cur = parentOf.get(cur) ?? null
        }
        expect(got.has(m.perms)).toBe(!disabled)
      }
    }
  })
})

import 'reflect-metadata'
import assert from 'node:assert/strict'
import { test } from 'node:test'
import { plainToInstance } from 'class-transformer'
import { validateSync } from 'class-validator'

import * as dtos from './system.dto'
import { RoleService } from './sys_role.service'
import { runWithTenant } from 'src/common/tenant_context'

const role = () => ({ roleId: 77, roleName: 'Operator', roleKey: 'operator', roleSort: 2, status: '0', menuCheckStrictly: true, deptCheckStrictly: true, tenantId: 0 })

test('role update accepts omitted menus while creation still requires an array', () => {
  assert.deepEqual(validateSync(plainToInstance(dtos.ReqUpdateSysRoleDto, role())), [])
  assert.ok(validateSync(plainToInstance(dtos.ReqAddSysRoleDto, role())).some(error => error.property === 'menuIds'))
  assert.ok(validateSync(plainToInstance(dtos.ReqUpdateSysRoleDto, { ...role(), menuIds: 'invalid' })).some(error => error.property === 'menuIds'))
})

test('role metadata updates preserve menus; explicit arrays replace or clear them', async () => {
  for (const menuIds of [undefined, [], [30]]) {
    let storedMenus = [10, 20]
    let menuReads = 0
    let updates = 0
    const manager = {
      create: (_entity, payload) => payload,
      update: async () => { updates++ },
      save: async (_entity, payload) => { updates++; return payload },
      delete: async () => { storedMenus = [] },
      insert: async (_table, rows) => { storedMenus = rows.map(row => row.menu_id) },
      query: async (sql, values) => {
        if (sql.startsWith('DELETE')) storedMenus = []
        else storedMenus = values.filter((_value, index) => index % 2 === 1)
      },
    }
    const service = Object.assign(Object.create(RoleService.prototype), {
      findById: async () => role(),
      roleRepository: { findOneBy: async () => null },
      menuService: { listByIdArr: async ids => { menuReads++; return ids.map(menuId => ({ menuId })) } },
      dataSource: { transaction: async operation => operation(manager) },
      userService: { getUserIdsByRoleId: async () => [], clearAllUserCacheBatch: async () => {} },
      findUserIdsByRoleIds: async () => [],
    })
    const payload = { ...role(), roleName: 'New name', ...(menuIds === undefined ? {} : { menuIds }) }
    await runWithTenant(0, () => service.addOrUpdate(payload))
    assert.equal(updates, 1)
    assert.deepEqual(storedMenus, menuIds === undefined ? [10, 20] : menuIds)
    assert.equal(menuReads, menuIds === undefined ? 0 : 1)
  }
})

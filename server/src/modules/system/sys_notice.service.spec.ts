import assert from 'node:assert/strict'
import { jest, test } from '@jest/globals'

import { runWithTenant } from 'src/common/tenant_context'
import { NoticeService } from './sys_notice.service'
import { SysNotice } from './system.entities'

jest.mock('src/common/env', () => ({ env: { tenantEnable: true, bizTimezone: 'Asia/Shanghai' } }))

test('notice update cannot recreate a deleted row and rechecks only unchanged rows in the same tenant', async () => {
  const where = { noticeId: 15, tenantId: 3 }
  const notice = Object.assign(new SysNotice(), where, { noticeTitle: 'title', noticeContent: 'content' })
  let exists = true
  let affected = 0
  let rechecks = 0
  const service = new NoticeService({
    findOneBy: async () => notice,
    update: async (filter: object, fields: object) => {
      assert.deepEqual(filter, where)
      assert.equal('tenantId' in fields || 'noticeId' in fields, false)
      return { affected }
    },
    existsBy: async (filter: object) => {
      assert.deepEqual(filter, where)
      rechecks++
      return exists
    },
  } as never)
  await runWithTenant(3, async () => {
    await assert.rejects(service.update(new SysNotice()), /公告不存在/)
    const draft = await service.findById(15)
    assert.ok(draft)
    draft.tenantId = 9
    exists = false
    await assert.rejects(service.update(draft), /公告不存在/)
    exists = true
    await service.update(draft)
    affected = 1
    await service.update(draft)
    assert.equal(rechecks, 2)
  })
})

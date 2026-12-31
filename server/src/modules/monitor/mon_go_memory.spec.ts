import assert from 'node:assert/strict'
import { jest, test } from '@jest/globals'

jest.mock('@nestjs-modules/ioredis', () => ({ InjectRedis: () => () => undefined }))
jest.mock('src/common/env', () => ({ env: { bizTimezone: 'Asia/Shanghai', isDev: true } }))

import { MonGoMemoryService, parseGoMemoryLimit } from './mon_go_memory.service'

test('Go memory config persists before broadcasting and preserves restore-startup zero', async () => {
  const events: string[] = []
  let row: { configId: number; configValue: string } | null = null
  const repository = {
    findOneBy: async () => row,
    insert: async (value: { configValue: string }) => { events.push('insert'); row = { configId: 1, configValue: value.configValue } },
    update: async (_where: unknown, value: { configValue: string }) => { events.push('update'); row = { configId: 1, configValue: value.configValue } },
  }
  const redis = {
    del: async () => { events.push('invalidate') },
    publish: async (_channel: string, payload: string) => {
      assert.deepEqual(JSON.parse(payload), { entity: 'go_memory_config', action: 'reload' })
      events.push('publish')
    },
  }
  const locks = { withLock: async (_key: string, action: () => Promise<unknown>) => action() }
  const service = new MonGoMemoryService(repository as never, redis as never, locks as never)
  assert.deepEqual(await service.getConfig(), { limitMiB: 0 })
  await service.saveConfig({ limitMiB: 6144 }, 'operator')
  assert.deepEqual(events, ['insert', 'invalidate', 'publish'])
  assert.deepEqual(await service.getConfig(), { limitMiB: 6144 })
  events.length = 0
  await service.saveConfig({ limitMiB: 0 }, 'operator')
  assert.deepEqual(events, ['update', 'invalidate', 'publish'])
  assert.deepEqual(await service.getConfig(), { limitMiB: 0 })
  for (const value of ['-1', '6GiB', '', '8589934592']) assert.throws(() => parseGoMemoryLimit(value))
})

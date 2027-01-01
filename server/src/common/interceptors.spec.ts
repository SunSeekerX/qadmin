jest.mock('@nestjs-modules/ioredis', () => ({
  InjectRedis: () => () => undefined,
}))
jest.mock('src/common/env', () => ({
  env: { adminSessionIdlePeriod: 604800, bizTimezone: 'Asia/Shanghai', isDev: true, httpLogMode: 'full' },
  bizDateRangeWhere: () => undefined,
}))

import { DataScopeInterceptor, parseValidDeptId } from './interceptors'
import { AdminKeys } from './sys_redis_keys'
import { ApiException } from './types'

describe('DataScopeInterceptor cross-stack dept_id contract', () => {
  it('parseValidDeptId normalizes missing, empty, zero, negative, and non-numeric values to null', () => {
    expect(parseValidDeptId(null)).toBeNull()
    expect(parseValidDeptId(undefined)).toBeNull()
    expect(parseValidDeptId('')).toBeNull()
    expect(parseValidDeptId('   ')).toBeNull()
    expect(parseValidDeptId('0')).toBeNull()
    expect(parseValidDeptId('-5')).toBeNull()
    expect(parseValidDeptId('1.5')).toBeNull()
    expect(parseValidDeptId('1; DROP TABLE sys_dept')).toBeNull()
    expect(parseValidDeptId('15')).toBe(15)
    expect(parseValidDeptId(' 101 ')).toBe(101)
  })

  it('does NOT throw 401 when dept_id key is absent (Go/Rust deptless login) or empty string (legacy NestJS)', async () => {
    const roles = JSON.stringify([
      { roleId: 2, roleKey: 'common', dataScope: '3' },
      { roleId: 3, roleKey: 'sub', dataScope: '4' },
    ])

    for (const deptRaw of [null, '', '   ', '0']) {
      const store = new Map<string, string>()
      store.set(AdminKeys.roles(7), roles)
      if (deptRaw !== null) store.set(AdminKeys.deptId(7), deptRaw)

      const redis = { get: jest.fn(async (k: string) => (store.has(k) ? store.get(k)! : null)) } as any
      const interceptor = new DataScopeInterceptor({} as any, redis)
      const req: any = { user: { userId: 7 } }

      await interceptor.setDataScope(req, { deptAlias: 'dept', userAlias: 'user' })
      expect(req.dataScope).toBe('(user.user_id = 7 OR user.user_id = 7)')
      expect(req.dataScope).not.toContain('dept_id = 0')
    }
  })

  it('applies dept scope when dept_id is a valid positive integer', async () => {
    const store = new Map<string, string>([
      [AdminKeys.roles(9), JSON.stringify([{ roleId: 2, roleKey: 'common', dataScope: '3' }])],
      [AdminKeys.deptId(9), '15'],
    ])
    const redis = { get: jest.fn(async (k: string) => (store.has(k) ? store.get(k)! : null)) } as any
    const interceptor = new DataScopeInterceptor({} as any, redis)
    const req: any = { user: { userId: 9 } }

    await interceptor.setDataScope(req, { deptAlias: 'dept', userAlias: 'user' })
    expect(req.dataScope).toBe('(dept.dept_id = 15)')
  })

  it('still throws 401 when roles key itself is missing', async () => {
    const redis = { get: jest.fn(async () => null) } as any
    const interceptor = new DataScopeInterceptor({} as any, redis)
    await expect(interceptor.setDataScope({ user: { userId: 9 } }, { deptAlias: 'dept', userAlias: 'user' })).rejects.toBeInstanceOf(
      ApiException,
    )
  })
})

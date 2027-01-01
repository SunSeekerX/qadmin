jest.mock('@nestjs-modules/ioredis', () => ({
  InjectRedis: () => () => undefined,
}))
jest.mock('src/common/env', () => ({
  env: { adminSessionIdlePeriod: 604800, bizTimezone: 'Asia/Shanghai', isDev: true },
  bizDateRangeWhere: () => undefined,
}))

import { LogService } from './mon_log.service'

describe('LogService sort allowlist (SQLi regression)', () => {
  const createMockQb = () => {
    const qb: any = {
      where: jest.fn().mockReturnThis(),
      orderBy: jest.fn().mockReturnThis(),
      addOrderBy: jest.fn().mockReturnThis(),
      skip: jest.fn().mockReturnThis(),
      take: jest.fn().mockReturnThis(),
      getManyAndCount: jest.fn().mockResolvedValue([[], 0]),
    }
    return qb
  }

  it('rejects SQL injection payloads in operLogList orderByColumn and maps allowlisted columns strictly', async () => {
    const operQb = createMockQb()
    const operRepo = { createQueryBuilder: jest.fn(() => operQb) } as any
    const svc = new LogService({} as any, operRepo, {} as any, {} as any)

    // 恶意 SQLi 与原型链键必须全部忽略，不得拼入 orderBy
    for (const malicious of [
      '(SELECT IF(1=1,SLEEP(3),0))',
      'operTime; DROP TABLE sys_user --',
      '__proto__',
      'constructor',
      'toString',
    ]) {
      operQb.orderBy.mockClear()
      await svc.operLogList({ orderByColumn: malicious, isAsc: 'descending', skip: 0, take: 10 } as any)
      expect(operQb.orderBy).not.toHaveBeenCalled()
    }

    // 白名单列 + 非法方向值（必须收口为 ASC/DESC）
    operQb.orderBy.mockClear()
    await svc.operLogList({ orderByColumn: 'operTime', isAsc: 'descending', skip: 0, take: 10 } as any)
    expect(operQb.orderBy).toHaveBeenCalledWith('operLog.operTime', 'DESC')

    operQb.orderBy.mockClear()
    await svc.operLogList({ orderByColumn: 'title', isAsc: 'ASC; DROP TABLE sys_user', skip: 0, take: 10 } as any)
    expect(operQb.orderBy).toHaveBeenCalledWith('operLog.title', 'ASC')
  })

  it('rejects SQL injection payloads in logininforList orderByColumn and maps allowlisted columns strictly', async () => {
    const loginQb = createMockQb()
    const loginRepo = { createQueryBuilder: jest.fn(() => loginQb) } as any
    const svc = new LogService(loginRepo, {} as any, {} as any, {} as any)

    for (const malicious of ['(SELECT SLEEP(3))', 'infoId DESC, (SELECT 1)', 'constructor']) {
      loginQb.orderBy.mockClear()
      await svc.logininforList({ orderByColumn: malicious, isAsc: 'ascending', skip: 0, take: 10 } as any)
      expect(loginQb.orderBy).not.toHaveBeenCalled()
    }

    loginQb.orderBy.mockClear()
    await svc.logininforList({ orderByColumn: 'riskScore', isAsc: 'descending', skip: 0, take: 10 } as any)
    expect(loginQb.orderBy).toHaveBeenCalledWith('logininfor.riskScore', 'DESC')
  })

  it('preserves ASC sorting on operTime/loginTime without overwriting via addOrderBy', async () => {
    const operQb = createMockQb()
    const loginQb = createMockQb()
    const svc = new LogService(
      { createQueryBuilder: jest.fn(() => loginQb) } as any,
      { createQueryBuilder: jest.fn(() => operQb) } as any,
      {} as any,
      {} as any,
    )

    await svc.operLogList({ orderByColumn: 'operTime', isAsc: 'ascending', skip: 0, take: 10 } as any)
    expect(operQb.orderBy).toHaveBeenCalledWith('operLog.operTime', 'ASC')
    expect(operQb.addOrderBy).not.toHaveBeenCalledWith('operLog.operTime', 'DESC')
    expect(operQb.addOrderBy).toHaveBeenCalledWith('operLog.operId', 'ASC')

    await svc.logininforList({ orderByColumn: 'loginTime', isAsc: 'ascending', skip: 0, take: 10 } as any)
    expect(loginQb.orderBy).toHaveBeenCalledWith('logininfor.loginTime', 'ASC')
    expect(loginQb.addOrderBy).not.toHaveBeenCalledWith('logininfor.loginTime', 'DESC')
    expect(loginQb.addOrderBy).toHaveBeenCalledWith('logininfor.infoId', 'ASC')
  })
})

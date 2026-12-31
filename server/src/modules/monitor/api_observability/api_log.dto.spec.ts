import { plainToInstance } from 'class-transformer'
import { validate } from 'class-validator'
import { jest } from '@jest/globals'

jest.mock('src/common/env', () => ({ env: { bizTimezone: 'Asia/Shanghai', isDev: true } }))

import { MonApiAccessQueryDto, ObservabilityErrorQueryDto } from './api_log.dto'

describe('共享日志查询运行时契约', () => {
  it.each(['', 'nestjs', 'go', 'rust'])('访问日志接受 runtime=%s', async (runtime) => {
    expect(await validate(plainToInstance(MonApiAccessQueryDto, { runtime }))).toEqual([])
  })

  it.each(['browser', 'nest', 'go', 'rust'])('错误日志接受 runtime=%s', async (runtime) => {
    expect(await validate(plainToInstance(ObservabilityErrorQueryDto, { runtime }))).toEqual([])
  })

  it('拒绝未定义的运行时', async () => {
    for (const input of [plainToInstance(MonApiAccessQueryDto, { runtime: 'unknown' }), plainToInstance(ObservabilityErrorQueryDto, { runtime: 'unknown' })]) {
      const errors = await validate(input)
      expect(errors.some((error) => error.property === 'runtime' && error.constraints?.isIn)).toBe(true)
    }
  })
})

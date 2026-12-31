import { Logger } from '@nestjs/common'
import type * as EnvMod from './env'
import type * as HttpLoggerMod from './http_logger'

const stripAnsi = (text: string): string => text.replace(/\x1b\[[0-9;]*m/g, '')

describe('http_logger compact/verbose mode', () => {
  let env: typeof EnvMod.env
  let httpLogger: typeof HttpLoggerMod
  let origEnv: { isDev: boolean; logLevel: string; logMode: typeof EnvMod.env.logMode; httpLogStyle: typeof EnvMod.env.httpLogStyle }

  beforeAll(() => {
    process.env.APP_ENV = 'development'
    process.env.DB_HOST = process.env.DB_HOST || '127.0.0.1'
    process.env.DB_USER = process.env.DB_USER || 'root'
    process.env.DB_DATABASE = process.env.DB_DATABASE || 'qadmin_test'
    process.env.REDIS_HOST = process.env.REDIS_HOST || '127.0.0.1'
    process.env.JWT_SECRET = process.env.JWT_SECRET || 'qadmin-unit-test-secret'
    // eslint-disable-next-line @typescript-eslint/no-require-imports
    env = (require('./env') as typeof EnvMod).env
    // eslint-disable-next-line @typescript-eslint/no-require-imports
    httpLogger = require('./http_logger') as typeof HttpLoggerMod
    origEnv = {
      isDev: env.isDev,
      logLevel: env.logLevel,
      logMode: env.logMode,
      httpLogStyle: env.httpLogStyle,
    }
  })

  afterEach(() => {
    env.isDev = origEnv.isDev
    env.logLevel = origEnv.logLevel
    env.logMode = origEnv.logMode
    env.httpLogStyle = origEnv.httpLogStyle
    jest.restoreAllMocks()
  })

  it('resolves compact/verbose mode and active style consistently with Go', () => {
    const cases: Array<{
      isDev: boolean
      logMode: 'compact' | 'verbose' | undefined
      httpLogStyle: 'compact' | 'httpie' | 'bordered' | 'off' | undefined
      wantCompact: boolean
      wantStyle: string
    }> = [
      { isDev: true, logMode: 'compact', httpLogStyle: 'bordered', wantCompact: true, wantStyle: 'compact' },
      { isDev: true, logMode: 'verbose', httpLogStyle: 'bordered', wantCompact: false, wantStyle: 'bordered' },
      { isDev: true, logMode: 'verbose', httpLogStyle: 'httpie', wantCompact: false, wantStyle: 'httpie' },
      { isDev: true, logMode: 'compact', httpLogStyle: 'off', wantCompact: true, wantStyle: 'off' },
      { isDev: true, logMode: undefined, httpLogStyle: 'bordered', wantCompact: false, wantStyle: 'bordered' },
      { isDev: true, logMode: undefined, httpLogStyle: 'compact', wantCompact: true, wantStyle: 'compact' },
      { isDev: false, logMode: 'compact', httpLogStyle: undefined, wantCompact: true, wantStyle: 'off' },
      { isDev: false, logMode: 'compact', httpLogStyle: 'bordered', wantCompact: true, wantStyle: 'compact' },
    ]

    for (const tc of cases) {
      env.isDev = tc.isDev
      env.logMode = tc.logMode
      env.httpLogStyle = tc.httpLogStyle
      expect(httpLogger.isCompactLogMode()).toBe(tc.wantCompact)
      expect(httpLogger.getActiveHttpLogStyle()).toBe(tc.wantStyle)
    }
  })

  it('formats outbound exchanges in strictly 1 to 3 lines while scrubbing secrets', () => {
    env.isDev = true
    env.logMode = 'compact'
    env.httpLogStyle = 'bordered'

    const outputs: string[] = []
    jest.spyOn(Logger.prototype, 'debug').mockImplementation((msg: unknown) => {
      outputs.push(stripAnsi(String(msg)))
    })

    // 1) 无 body -> 仅 1 行
    httpLogger.logHttpExchange(
      { method: 'GET', url: 'https://api.example.com/health' },
      { status: 200, durationMs: 12 },
      'TEST',
    )
    expect(outputs).toHaveLength(1)
    expect(outputs[0].split('\n')).toHaveLength(1)

    // 2) 多行 JSON + 敏感字段 -> 严格 3 行且密码/令牌脱敏为 ***
    httpLogger.logHttpExchange(
      {
        method: 'POST',
        url: 'https://api.example.com/v1/login',
        body: {
          username: 'alice',
          password: 'super-secret-password',
          accessToken: 'tok-secret-123',
          note: '第一行\n第二行\n' + '很长的文本'.repeat(40),
        },
      },
      {
        status: 200,
        body: JSON.stringify({ ok: true, token: 'resp-secret-456', detail: '响应内容\n'.repeat(50) }, null, 2),
        durationMs: 88,
      },
      'AUTH',
    )
    expect(outputs).toHaveLength(2)
    const lines = outputs[1].split('\n')
    expect(lines).toHaveLength(3)
    expect(lines[0]).toContain('[AUTH]')
    expect(lines[1]).toContain('=> ')
    expect(lines[1]).not.toContain('super-secret-password')
    expect(lines[1]).not.toContain('tok-secret-123')
    expect(lines[1]).toContain('"password":"***"')
    expect(lines[2]).toContain('<= ')
    expect(lines[2]).not.toContain('resp-secret-456')
    expect(lines[2]).toContain('"token":"***"')

    // 3) 二进制响应占位
    httpLogger.logHttpExchange(
      { method: 'GET', url: 'https://cdn.example.com/a.bin' },
      { status: 200, headers: { 'content-type': 'application/octet-stream' }, body: '<binary application/octet-stream 128 bytes>' },
      'BIN',
    )
    const binLines = outputs[2].split('\n')
    expect(binLines).toHaveLength(2)
    expect(binLines[1]).toContain('<binary application/octet-stream 128 bytes>')

    // 4) verbose 模式还原 bordered 多行格式
    env.logMode = 'verbose'
    httpLogger.logHttpExchange(
      { method: 'POST', url: 'https://api.example.com/v1/item', headers: { authorization: 'Bearer secret-xyz' }, body: { a: 1 } },
      { status: 200, body: { ok: true }, durationMs: 15 },
      'VERBOSE',
    )
    expect(outputs[3].split('\n').length).toBeGreaterThan(3)
    expect(outputs[3]).toContain('REQUEST')
    expect(outputs[3]).not.toContain('secret-xyz')

    // 5) fetch 自动解压后保留 content-encoding: gzip 头的 429 错误响应保留正文摘要; 真正未解压 Buffer 仍占位
    env.logMode = 'compact'
    httpLogger.logHttpExchange(
      { method: 'POST', url: 'https://api.example.com/v1/sync' },
      {
        status: 429,
        headers: { 'content-type': 'application/json', 'content-encoding': 'gzip' },
        body: JSON.stringify({ error: { message: 'rate limit exceeded' }, token: 'secret-tok' }),
        durationMs: 32,
      },
      'GZIP',
    )
    expect(outputs[4]).not.toContain('<encoded body')
    expect(outputs[4]).toContain('rate limit exceeded')
    expect(outputs[4]).not.toContain('secret-tok')

    httpLogger.logHttpExchange(
      { method: 'GET', url: 'https://api.example.com/raw' },
      { status: 200, headers: { 'content-encoding': 'br' }, body: Buffer.from([0x1f, 0x8b, 0x08, 0x00]) as unknown as string },
      'RAWBR',
    )
    expect(outputs[5]).toContain('<encoded body 4 bytes; content-encoding=br>')

    // 6) 超长 URL + 大量宽字符中文在 120 列终端严格 <= 3 条显示行(计入首行 52 列 logger 前缀)
    httpLogger.logHttpExchange(
      {
        method: 'POST',
        url: 'https://api.example.com/v1/long/' + 'segment/'.repeat(15) + '?k=1234567890',
        body: { note: '中文请求内容'.repeat(80) },
      },
      { status: 200, body: { msg: '中文响应内容'.repeat(80) }, durationMs: 42 },
      'WIDTH',
    )
    const widthLines = outputs[6].split('\n')
    expect(widthLines).toHaveLength(3)
    expect(httpLogger.displayWidth(widthLines[0])).toBeLessThanOrEqual(httpLogger.briefHttpHeaderCols())
    expect(httpLogger.displayWidth(widthLines[1])).toBeLessThanOrEqual(httpLogger.BRIEF_TERMINAL_COLS)
    expect(httpLogger.displayWidth(widthLines[2])).toBeLessThanOrEqual(httpLogger.BRIEF_TERMINAL_COLS)
  })
})

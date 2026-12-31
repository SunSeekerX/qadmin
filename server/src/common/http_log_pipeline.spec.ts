import assert from 'node:assert/strict'

import { Controller, Get, HttpException, Logger, Module } from '@nestjs/common'
import { APP_FILTER, APP_INTERCEPTOR, NestFactory, Reflector } from '@nestjs/core'
import { stripVTControlCharacters } from 'node:util'
import type { Request, Response } from 'express'

import { env } from './env'
import { CustomLogger } from './custom_logger'
import { AllExceptionsFilter } from './filter'
import { LogInterceptor, OperationLogInterceptor } from './interceptors'
import { briefInterceptorAccessCols, formatBriefAccessMessage, formatBriefBodyMessages, logHttpExchange } from './http_logger'

jest.mock('src/shared/shared.service', () => ({ SharedService: class {} }))
jest.mock('src/modules/monitor/mon_log.service', () => ({ LogService: class {} }))
jest.mock('./env', () => {
  Object.assign(process.env, {
    APP_ENV: 'development', DB_HOST: '127.0.0.1', DB_PORT: '1', DB_USER: 'fixture', DB_DATABASE: 'fixture',
    REDIS_HOST: '127.0.0.1', REDIS_PORT: '1', JWT_SECRET: 'isolated-http-log-test',
  })
  return jest.requireActual('./env')
})

@Controller()
class LogFixtureController {
  @Get('unexpected')
  unexpected(): never { throw new Error('fixture unexpected failure') }

  @Get('http')
  http(): never { throw new HttpException('fixture HTTP failure', 500) }

  @Get('ok')
  ok(): object { return { note: '中文'.repeat(300) } }
}

@Module({
  controllers: [LogFixtureController],
  providers: [
    { provide: APP_FILTER, useClass: AllExceptionsFilter },
    { provide: APP_INTERCEPTOR, useClass: LogInterceptor },
    { provide: APP_INTERCEPTOR, useValue: new OperationLogInterceptor(new Reflector(), {} as any, {} as any, {} as any) },
  ],
})
class LogFixtureModule {}

const renderedLines = (text: string): string[] => stripVTControlCharacters(text).replace(/\r\n/g, '\n').trimEnd().split('\n')
const assertFits = (text: string, count: number): void => {
  const lines = renderedLines(text)
  assert.ok(lines.length <= count, text)
  for (const line of lines) {
    const width = Array.from(line).reduce((sum, char) => sum + (/[\u4e00-\u9fff]/.test(char) ? 2 : 1), 0)
    assert.ok(width <= 120, 'width=' + width + '\n' + text)
  }
}

test('compact logs include real logger prefixes and keep full trace through the Nest error pipeline', async () => {
  const saved = { isDev: env.isDev, logLevel: env.logLevel, logMode: env.logMode, httpLogStyle: env.httpLogStyle }
  Object.assign(env, { isDev: true, logLevel: 'debug', logMode: 'compact', httpLogStyle: 'bordered' })
  const descriptor = Object.getOwnPropertyDescriptor(process, 'pid')!
  const out = process.stdout.write, err = process.stderr.write
  let capture = false, output = ''
  const intercept = (original: typeof process.stdout.write, stream: NodeJS.WriteStream): typeof process.stdout.write =>
    ((chunk: any, ...args: any[]) => {
      if (!capture || typeof chunk !== 'string') return original.call(stream, chunk, ...args as [])
      output += String(chunk)
      const callback = args.find(arg => typeof arg === 'function')
      callback?.()
      return true
    }) as typeof process.stdout.write
  process.stdout.write = intercept(out, process.stdout)
  process.stderr.write = intercept(err, process.stderr)
  const app = await NestFactory.create(LogFixtureModule, { logger: new CustomLogger('App', { colors: false, logLevels: ['debug'] }), abortOnError: false })
  const trace = 't'.repeat(64)
  app.use((req: Request, res: Response, next: () => void) => {
    res.locals._traceId = trace
    next()
  })
  try {
    await app.listen(0, '127.0.0.1')
    const address = app.getHttpServer().address()
    for (const path of ['unexpected', 'http', 'ok']) {
      output = ''; capture = true
      const response = await fetch('http://127.0.0.1:' + address.port + '/' + path, { signal: AbortSignal.timeout(5000) })
      await response.text()
      capture = false
      assert.equal(response.status, path === 'ok' ? 200 : 500)
      assert.ok(output.includes('trace=' + trace), output)
      assert.ok(!/\n\s+at /.test(output), output)
      assert.equal((output.match(/trace=/g) ?? []).length, 1, 'duplicate request logs:\n' + output)
      assertFits(output, 3)
    }

    for (const pid of [123456, 2147483647]) {
      Object.defineProperty(process, 'pid', { ...descriptor, value: pid })
      const access = formatBriefAccessMessage(500, 'POST', '/api/' + 'segment/'.repeat(50),
        ' | 1800000ms | 2001:0db8:85a3:0000:0000:8a2e:0370:7334 | trace=' + trace, briefInterceptorAccessCols())
      const logger = new CustomLogger('LogInterceptor', { colors: false, logLevels: ['debug'] })
      output = ''; capture = true
      logger.error(access)
      for (const message of formatBriefBodyMessages('request'.repeat(50), 'response'.repeat(50), 3 - access.split('\n').length, briefInterceptorAccessCols())) logger.debug(message)
      capture = false
      assert.ok(output.includes(trace), output)
      assertFits(output, 3)
    }

    output = ''; capture = true
    logHttpExchange({ method: 'GET', url: 'https://cdn.example.test/file?sig=' + 'abcdef'.repeat(120) }, { status: 200 }, 'Download', { compact: true })
    capture = false
    assertFits(output, 1)
    assert.ok(output.includes('200'), output)

    env.logMode = 'verbose'
    Object.defineProperty(process, 'pid', descriptor)
    output = ''; capture = true
    const verbose = await fetch('http://127.0.0.1:' + address.port + '/http', { signal: AbortSignal.timeout(5000) })
    await verbose.text()
    capture = false
    assert.ok(renderedLines(output).length > 3, output)
    assert.ok(output.includes('fixture HTTP failure'), output)
  } finally {
    capture = false
    Object.defineProperty(process, 'pid', descriptor)
    await app.close()
    process.stdout.write = out
    process.stderr.write = err
    Object.assign(env, saved)
    Logger.overrideLogger(new CustomLogger('App'))
  }
})

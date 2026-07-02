import { ConsoleLogger, LogLevel } from '@nestjs/common'

import { env } from './env'

const bizTimeFormatter = new Intl.DateTimeFormat(undefined, {
  year: 'numeric', month: '2-digit', day: '2-digit',
  hour: 'numeric', minute: 'numeric', second: 'numeric',
  timeZone: env.bizTimezone,
})

export class CustomLogger extends ConsoleLogger {
  protected getTimestamp(): string {
    return bizTimeFormatter.format(Date.now())
  }

  protected printMessages(messages: unknown[], context?: string, logLevel?: LogLevel, writeStreamType?: 'stdout' | 'stderr', errorStack?: unknown) {
    const stream = logLevel === 'warn' || logLevel === 'error' || logLevel === 'fatal' ? 'stderr' : writeStreamType
    super.printMessages(messages, context, logLevel, stream, errorStack)
  }
}

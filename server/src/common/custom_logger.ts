import { ConsoleLogger, LogLevel } from '@nestjs/common'

import { env } from './env'

// locale 锁定 zh-CN + 24 小时制：输出恒为 2026/07/03 21:25:42；不锁定时容器默认 en-US 会渲染成 07/03/2026, 4:07:00 PM
const bizTimeFormatter = new Intl.DateTimeFormat('zh-CN', {
  year: 'numeric', month: '2-digit', day: '2-digit',
  hour: 'numeric', minute: 'numeric', second: 'numeric',
  hour12: false,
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

import { stripVTControlCharacters } from 'node:util'
import { ConsoleLogger, LogLevel } from '@nestjs/common'

import { env } from './env'

// locale 锁定 sv-SE + 24 小时制：输出恒为 2026-07-03 21:25:42（与 Go/Rust 端日志时间格式对齐）；不锁定时容器默认 en-US 会渲染成 07/03/2026, 4:07:00 PM
const bizTimeFormatter = new Intl.DateTimeFormat('sv-SE', {
  year: 'numeric', month: '2-digit', day: '2-digit',
  hour: '2-digit', minute: '2-digit', second: '2-digit',
  hour12: false,
  timeZone: env.bizTimezone,
})

export class CustomLogger extends ConsoleLogger {
  messageColumns(context: string, columns: number): number {
    const prefix = this.formatMessage('debug', '', this.formatPid(process.pid), 'DEBUG'.padStart(7, ' '), this.formatContext(context), '')
    return columns - stripVTControlCharacters(prefix).replace(/\r?\n$/, '').length
  }

  protected getTimestamp(): string {
    return bizTimeFormatter.format(Date.now())
  }

  protected printMessages(messages: unknown[], context?: string, logLevel?: LogLevel, writeStreamType?: 'stdout' | 'stderr', errorStack?: unknown) {
    const stream = logLevel === 'warn' || logLevel === 'error' || logLevel === 'fatal' ? 'stderr' : writeStreamType
    super.printMessages(messages, context, logLevel, stream, errorStack)
  }
}

const layoutLogger = new CustomLogger()
export const logMessageColumns = (context: string, columns: number): number => layoutLogger.messageColumns(context, columns)

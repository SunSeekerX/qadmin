import { Logger as NestLogger } from '@nestjs/common'
import { Logger as TypeOrmLogger } from 'typeorm'

// ========== 慢查询数据结构 ==========

export interface SlowQuery {
  sql: string
  params: any[]
  durationMs: number
  timestamp: number
  isError: boolean
  error?: string
  stack?: string
}

// ========== 环形缓冲区 ==========

export class SlowQueryCollector {
  private buffer: SlowQuery[] = []
  private pointer = 0

  constructor(private capacity = 200) {}

  add(entry: SlowQuery): void {
    if (this.buffer.length < this.capacity) {
      this.buffer.push(entry)
    } else {
      this.buffer[this.pointer] = entry
    }
    this.pointer = (this.pointer + 1) % this.capacity
  }

  getAll(): SlowQuery[] {
    if (this.buffer.length < this.capacity) return [...this.buffer].reverse()
    return [...this.buffer.slice(this.pointer), ...this.buffer.slice(0, this.pointer)].reverse()
  }

  clear(): void {
    this.buffer = []
    this.pointer = 0
  }

  get size(): number { return this.buffer.length }
}

// 全局单例
export const slowQueryCollector = new SlowQueryCollector(200)

// ========== TypeORM 自定义 Logger ==========

export class TypeOrmSlowQueryLogger implements TypeOrmLogger {
  private logger = new NestLogger('TypeORM')
  private enableQueryLog: boolean

  constructor(dbLogging?: boolean | string | string[]) {
    // dbLogging 为 true 或包含 'query' 时记录普通查询
    this.enableQueryLog = dbLogging === true || (Array.isArray(dbLogging) && dbLogging.includes('query'))
  }

  logQuery(query: string, parameters?: any[]): void {
    if (this.enableQueryLog) this.logger.log(`Query: ${query.slice(0, 500)}`)
  }

  logQueryError(error: string | Error, query: string, parameters?: any[]): void {
    const errMsg = error instanceof Error ? error.message : error
    this.logger.error(`Query error: ${errMsg}\n${query}`)
    slowQueryCollector.add({
      sql: query,
      params: parameters ?? [],
      durationMs: 0,
      timestamp: Date.now(),
      isError: true,
      error: errMsg,
    })
  }

  logQuerySlow(time: number, query: string, parameters?: any[]): void {
    this.logger.warn(`Slow query (${time}ms): ${query.slice(0, 200)}`)
    const stack = new Error().stack?.split('\n').slice(2, 7).join('\n')
    slowQueryCollector.add({
      sql: query,
      params: parameters ?? [],
      durationMs: time,
      timestamp: Date.now(),
      isError: false,
      stack,
    })
  }

  logSchemaBuild(message: string): void { this.logger.log(message) }
  logMigration(message: string): void { this.logger.log(message) }
  log(level: 'log' | 'info' | 'warn', message: any): void {
    if (level === 'warn') this.logger.warn(message)
    else this.logger.log(message)
  }
}

import { Logger, ServiceUnavailableException } from '@nestjs/common'
import type { ClickHouseService } from 'src/shared/clickhouse.service'

export interface ChBatchWriterOptions {
  table: string
  label: string
  batchSize: number
  maxBuffer: number
  dropStep: number
  flushIntervalMs: number
  flushOnBatchFull?: boolean
  retryBackoffMs?: number
  shutdownBudgetMs?: number
}

// ClickHouse 异步缓冲批量写入器：有界队列溢出丢弃 + 失败退避不重放 + 关停排空预算
export class ChBatchWriter<Row> {
  private readonly buffer: Row[] = []
  private flushing: Promise<void> | null = null
  private timer: ReturnType<typeof setInterval> | null = null
  private closed = false
  private retryAt = 0
  private overflowLogAt = 0
  private dropped = 0
  private readonly retryBackoffMs: number
  private readonly shutdownBudgetMs: number

  constructor(
    private readonly ch: ClickHouseService,
    private readonly logger: Logger,
    private readonly opts: ChBatchWriterOptions,
  ) {
    this.retryBackoffMs = opts.retryBackoffMs ?? 5000
    this.shutdownBudgetMs = opts.shutdownBudgetMs ?? 5000
  }

  start(): void {
    if (this.timer) return
    this.timer = setInterval(() => {
      void this.flush().catch((error) => this.logFailure(`${this.opts.label}定时刷新失败`, error))
    }, this.opts.flushIntervalMs)
  }

  enqueue(row: Row): void {
    if (this.closed) return
    if (this.buffer.length >= this.opts.maxBuffer) {
      this.buffer.splice(0, this.opts.dropStep)
      this.dropped += this.opts.dropStep
      if (Date.now() - this.overflowLogAt >= 60000) {
        this.overflowLogAt = Date.now()
        this.logger.warn(`${this.opts.label}队列已满 max=${this.opts.maxBuffer},累计丢弃 ${this.dropped} 条`)
      }
    }
    this.buffer.push(row)
    if (this.opts.flushOnBatchFull && this.buffer.length >= this.opts.batchSize) {
      void this.flush().catch((error) => this.logFailure(`${this.opts.label}刷新失败`, error))
    }
  }

  flush(timeoutMs = 5000): Promise<void> {
    if (this.flushing) return this.flushing
    if (!this.buffer.length || Date.now() < this.retryAt) return Promise.resolve()
    const batch = this.buffer.splice(0, this.opts.batchSize)
    this.flushing = this.ch
      .insert(this.opts.table, batch, timeoutMs)
      .catch((error) => {
        // MergeTree 写超时可能已经提交,不重放未知结果.
        this.retryAt = Date.now() + this.retryBackoffMs
        this.logFailure(`${this.opts.label}批量写入失败 rows=${batch.length},本批不重放`, error)
      })
      .finally(() => {
        this.flushing = null
        if (this.opts.flushOnBatchFull && !this.closed && this.buffer.length >= this.opts.batchSize && Date.now() >= this.retryAt) {
          setImmediate(() => {
            void this.flush().catch((error) => this.logFailure(`${this.opts.label}刷新失败`, error))
          })
        }
      })
    return this.flushing
  }

  async shutdown(): Promise<void> {
    this.closed = true
    if (this.timer) {
      clearInterval(this.timer)
      this.timer = null
    }
    const deadline = Date.now() + this.shutdownBudgetMs
    if (this.flushing) await this.flushing
    while (this.buffer.length && Date.now() < deadline && Date.now() >= this.retryAt) {
      await this.flush(Math.max(1, deadline - Date.now()))
    }
    if (this.buffer.length) {
      this.logger.warn(`${this.opts.label}关停预算耗尽,未写入 ${this.buffer.length} 条`)
    }
  }

  get isClosed(): boolean {
    return this.closed
  }

  private logFailure(message: string, error: unknown): void {
    this.logger.error(message, error instanceof Error ? error.stack : String(error))
  }
}

export const mutateChLogs = async (
  ch: ClickHouseService,
  logger: Logger,
  label: string,
  sql: string,
  params?: Record<string, unknown>,
): Promise<void> => {
  try {
    await ch.command(sql, { params, signal: AbortSignal.timeout(30000) })
  } catch (error) {
    logger.error(`${label}清理失败`, error instanceof Error ? error.stack : String(error))
    throw new ServiceUnavailableException('日志清理结果未确认,请刷新核对')
  }
}

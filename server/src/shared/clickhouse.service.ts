import { Injectable, Logger, OnModuleInit, OnModuleDestroy } from '@nestjs/common'
import { createClient, ClickHouseClient } from '@clickhouse/client'

import { env } from 'src/common/env'
import { ClickHouseUnavailableException } from 'src/common/types'

@Injectable()
export class ClickHouseService implements OnModuleInit, OnModuleDestroy {
  private readonly logger = new Logger(ClickHouseService.name)
  // 统计读查询超时: CH 仅用于分析(可丢), 故障/过载时快速失败降级, 不被 client 级 30s 拖垮请求
  private readonly readTimeoutMs = 8000
  // 探活超时: 启动期/后台重试都用 5s 快速判定, 不让 CH 故障拖慢启动
  private readonly probeTimeoutMs = 5000
  private client: ClickHouseClient
  // CH 弱依赖化: 启动探活失败不阻塞启动(CH 仅分析库, 随时可丢, 禁止业务依赖), 后台 30s 重试探活直到成功
  // 未就绪期间 insert/query/command 快速抛 ClickHouseUnavailableException(与运行中 CH 故障同一错误形态);
  // 运行中瞬时失败不回翻 available(HTTP 每请求独立, CH 恢复后自动通, 已有 8s 读超时降级) [人工决策-2026-06-05 22:07:28]
  private available = false
  private probeTimer: NodeJS.Timeout | null = null

  async onModuleInit() {
    this.client = createClient({
      url: env.clickhouseUrl,
      username: env.clickhouseUser,
      password: env.clickhousePassword,
      database: env.clickhouseDatabase,
      request_timeout: 30_000,
      clickhouse_settings: {
        date_time_input_format: 'best_effort',
      },
    })
    await this.probe()
    if (!this.available) {
      this.logger.warn('ClickHouse 暂不可用, 服务继续启动, 后台 30s 间隔重试探活')
      this.probeTimer = setInterval(async () => {
        await this.probe()
        if (this.available && this.probeTimer) {
          clearInterval(this.probeTimer)
          this.probeTimer = null
        }
      }, 30_000)
    }
  }

  // 探活: SELECT 1 成功即置 available, 仅做"未就绪 → 就绪"单向翻转
  private async probe(): Promise<void> {
    try {
      const result = await this.client.query({
        query: 'SELECT 1',
        format: 'JSONEachRow',
        abort_signal: AbortSignal.timeout(this.probeTimeoutMs),
      })
      await result.json()
      this.available = true
      this.logger.log('ClickHouse 连接成功')
    } catch (e) {
      this.logger.error(`ClickHouse 探活失败: ${e instanceof Error ? (e.stack || e.message) : e}`)
    }
  }

  async onModuleDestroy() {
    if (this.probeTimer) clearInterval(this.probeTimer)
    await this.client?.close()
  }

  // 高频写入（stats 专用）: async_insert, 不等确认, 丢 5s 可接受
  async insertAsync(table: string, rows: Record<string, any>[]): Promise<void> {
    if (rows.length === 0) return
    if (!this.available) throw new ClickHouseUnavailableException()
    await this.client.insert({
      table,
      values: rows,
      format: 'JSONEachRow',
      clickhouse_settings: {
        async_insert: 1,
        wait_for_async_insert: 0,
      },
    })
  }

  // 同步写入: 等待确认后返回（learned_snapshot/kiro_rpm_history 用, 写后才清内存）
  async insert(table: string, rows: Record<string, any>[], timeoutMs = 30000): Promise<void> {
    if (rows.length === 0) return
    if (!this.available) throw new ClickHouseUnavailableException()
    await this.client.insert({
      table,
      values: rows,
      format: 'JSONEachRow', abort_signal: AbortSignal.timeout(timeoutMs),
    })
  }

  // 查询, 返回 T[]。CH 仅用于统计分析: 失败/超时(8s)统一记堆栈并抛 ClickHouseUnavailableException。
  // 决策读(结算/校准/快照前置)据此中止写; 展示读经 filter 返回 code=503"统计暂不可用", 不伪装成空/0
  async query<T = Record<string, any>>(sql: string, params?: Record<string, any>): Promise<T[]> {
    if (!this.available) throw new ClickHouseUnavailableException()
    try {
      const result = await this.client.query({
        query: sql,
        query_params: params,
        format: 'JSONEachRow',
        abort_signal: AbortSignal.timeout(this.readTimeoutMs),
      })
      return result.json() as Promise<T[]>
    } catch (e) {
      this.logger.error(`ClickHouse 查询失败: ${sql.slice(0, 200)}\n${e instanceof Error ? (e.stack || e.message) : `${e}`}`)
      throw new ClickHouseUnavailableException()
    }
  }

  // 执行 DDL / 无返回值的命令
  async command(sql: string, options?: { params?: Record<string, unknown>; signal?: AbortSignal }): Promise<void> {
    if (!this.available) throw new ClickHouseUnavailableException()
    await this.client.command({ query: sql, query_params: options?.params, abort_signal: options?.signal ?? AbortSignal.timeout(30000) })
  }
}

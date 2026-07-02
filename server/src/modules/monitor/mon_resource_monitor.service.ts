import { Injectable, Logger, OnModuleInit } from '@nestjs/common'
import { InjectRepository, InjectDataSource } from '@nestjs/typeorm'
import { Repository, DataSource, LessThan } from 'typeorm'
import { Cron } from '@nestjs/schedule'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'

import { env } from 'src/common/env'
import { MonTableSizeSnapshot } from './monitor.entities'
import { SysKeys, SysRedisKeyLimits } from '../sys_redis_keys'
import { MonCronTrackerService } from './mon_cron_tracker.service'

@Injectable()
export class MonResourceMonitorService implements OnModuleInit {
  private readonly logger = new Logger(MonResourceMonitorService.name)

  constructor(
    @InjectRepository(MonTableSizeSnapshot) private readonly snapshotRepo: Repository<MonTableSizeSnapshot>,
    @InjectDataSource() private readonly dataSource: DataSource,
    @InjectRedis() private readonly redis: Redis,
    private readonly cronTracker: MonCronTrackerService,
  ) {}

  onModuleInit() {
    this.cronTracker.register('resource.collectTableSizes', { group: 'monitor', description: '表大小采集（每 6 小时）', cronExpr: '0 15 */6 * * *' })
    this.cronTracker.register('resource.collectRedisMemory', { group: 'monitor', description: 'Redis 内存采集（每小时）', cronExpr: '0 30 * * * *' })
  }

  // ========== 表大小采集 ==========

  // 分布式锁去重：每个 PM2 worker 都跑 @Cron，抢到锁的才执行（对齐 job.service 的去重模式）
  @Cron('0 15 */6 * * *', { timeZone: env.bizTimezone })
  async collectTableSizes() {
    return this.cronTracker.trackWithLock('resource.collectTableSizes', () => this._collectTableSizes(), 120_000)
  }

  private async _collectTableSizes() {
    const rows: any[] = await this.dataSource.query(`SHOW TABLE STATUS`)
    const now = new Date()
    const snapshots = rows.map((r) => ({
      snapshotAt: now,
      tableName: r.Name,
      tableRows: String(r.Rows ?? 0),
      dataSizeMb: String(((r.Data_length ?? 0) / 1024 / 1024).toFixed(2)),
      indexSizeMb: String(((r.Index_length ?? 0) / 1024 / 1024).toFixed(2)),
    }))
    if (snapshots.length) await this.snapshotRepo.insert(snapshots)
    // 清理 30 天前快照
    await this.snapshotRepo.delete({ snapshotAt: LessThan(new Date(Date.now() - 30 * 86400000)) })
    this.logger.debug(`采集 ${rows.length} 张表大小`)
  }

  // 最新快照
  async getLatestTableSizes(): Promise<any[]> {
    const latest = await this.snapshotRepo.createQueryBuilder('s')
      .select('MAX(s.snapshotAt)', 'maxAt')
      .getRawOne()
    if (!latest?.maxAt) return []
    return this.snapshotRepo.find({
      where: { snapshotAt: latest.maxAt },
      order: { dataSizeMb: 'DESC' },
    })
  }

  // 指定表的趋势
  async getTableSizeTrend(tableName: string, days = 7): Promise<any[]> {
    const cutoff = new Date(Date.now() - days * 86400000)
    return this.snapshotRepo.createQueryBuilder('s')
      .where('s.tableName = :tableName AND s.snapshotAt > :cutoff', { tableName, cutoff })
      .orderBy('s.snapshotAt', 'ASC')
      .getMany()
  }

  // ========== Redis 内存采集 ==========

  @Cron('0 30 * * * *', { timeZone: env.bizTimezone })
  async collectRedisMemory() {
    return this.cronTracker.trackWithLock('resource.collectRedisMemory', () => this._collectRedisMemory(), 120_000)
  }

  private async _collectRedisMemory() {
    const info = await this.redis.info('memory')
    const dbsize = await this.redis.dbsize()

    const usedMemoryMatch = info.match(/used_memory:(\d+)/)
    const usedMemory = usedMemoryMatch ? Number(usedMemoryMatch[1]) : 0
    const usedMemoryHumanMatch = info.match(/used_memory_human:(.+)/)
    const usedMemoryHuman = usedMemoryHumanMatch ? usedMemoryHumanMatch[1].trim() : '0B'

    // SCAN 采样 + MEMORY USAGE (pipeline 批量)
    const sampleSize = 2000
    const topN = 50
    const keySizes: { key: string; bytes: number; type: string; ttl: number }[] = []

    let cursor = '0'
    let scanned = 0
    do {
      const [nextCursor, keys] = await this.redis.scan(cursor, 'COUNT', 200)
      cursor = nextCursor
      if (!keys.length) continue

      const batch = keys.slice(0, Math.min(keys.length, sampleSize - scanned))
      const pipeline = this.redis.pipeline()
      for (const key of batch) {
        pipeline.call('MEMORY', 'USAGE', key)
        pipeline.type(key)
        pipeline.ttl(key)
      }
      const results = await pipeline.exec()

      for (let i = 0; i < batch.length; i++) {
        const [errB, valB] = results[i * 3] ?? [null, 0]
        const [errT, valT] = results[i * 3 + 1] ?? [null, 'unknown']
        const [errTTL, valTTL] = results[i * 3 + 2] ?? [null, -1]
        keySizes.push({
          key: batch[i],
          bytes: errB ? 0 : Number(valB ?? 0),
          type: errT ? 'unknown' : String(valT ?? 'unknown'),
          ttl: errTTL ? -1 : Number(valTTL ?? -1),
        })
      }
      scanned += batch.length
    } while (cursor !== '0' && scanned < sampleSize)

    // 排序取 top-N
    keySizes.sort((a, b) => b.bytes - a.bytes)
    const topKeys = keySizes.slice(0, topN)

    // 按前缀聚合
    const prefixMap = new Map<string, { count: number; totalBytes: number }>()
    for (const k of keySizes) {
      const parts = k.key.split(':')
      const prefix = parts.length >= 2 ? parts.slice(0, 2).join(':') : parts[0]
      const entry = prefixMap.get(prefix)
      if (entry) { entry.count++; entry.totalBytes += k.bytes }
      else prefixMap.set(prefix, { count: 1, totalBytes: k.bytes })
    }
    const prefixStats = [...prefixMap.entries()]
      .map(([prefix, v]) => ({ prefix, ...v }))
      .sort((a, b) => b.totalBytes - a.totalBytes)
      .slice(0, 30)

    const snapshot = {
      snapshotAt: new Date().toISOString(),
      totalKeys: dbsize,
      usedMemory,
      usedMemoryHuman,
      sampledKeys: scanned,
      topKeys,
      prefixStats,
    }

    const pipeline2 = this.redis.pipeline()
    pipeline2.lpush(SysKeys.redisMemSnapshot, JSON.stringify(snapshot))
    pipeline2.ltrim(SysKeys.redisMemSnapshot, 0, SysRedisKeyLimits.MEM_SNAPSHOT_MAX - 1)
    await pipeline2.exec()

    this.logger.debug(`Redis 采样 ${scanned} key, top1: ${topKeys[0]?.key ?? '-'} (${topKeys[0]?.bytes ?? 0} bytes)`)
  }

  // 最新 Redis 内存快照
  async getLatestRedisMemory(): Promise<any> {
    const raw = await this.redis.lindex(SysKeys.redisMemSnapshot, 0)
    return raw ? JSON.parse(raw) : null
  }

  // Redis 内存历史（仅汇总，不含 topKeys 详情）
  async getRedisMemoryHistory(limit = 24): Promise<any[]> {
    const raws = await this.redis.lrange(SysKeys.redisMemSnapshot, 0, limit - 1)
    return raws.map((r) => {
      const d = JSON.parse(r)
      return { snapshotAt: d.snapshotAt, totalKeys: d.totalKeys, usedMemory: d.usedMemory, usedMemoryHuman: d.usedMemoryHuman, sampledKeys: d.sampledKeys }
    })
  }
}

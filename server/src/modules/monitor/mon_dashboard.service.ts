import { Injectable } from '@nestjs/common'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { InjectDataSource } from '@nestjs/typeorm'
import { DataSource } from 'typeorm'
import Redis from 'ioredis'

// Redis INFO 文本解析为扁平对象（key:value 行，# Section 头忽略）
const parseRedisInfo = (text: string): Record<string, string> => {
  const result: Record<string, string> = {}
  for (const line of text.split('\n')) {
    const trimmed = line.trim()
    if (!trimmed || trimmed.startsWith('#')) continue
    const idx = trimmed.indexOf(':')
    if (idx === -1) continue
    result[trimmed.slice(0, idx)] = trimmed.slice(idx + 1)
  }
  return result
}

@Injectable()
export class MonDashboardService {
  constructor(
    @InjectRedis() private readonly redis: Redis,
    @InjectDataSource() private readonly dataSource: DataSource,
  ) {}

  // MySQL 状态
  async getMysqlStatus() {
    const [versionResult] = await this.dataSource.query(`SELECT VERSION() as version`)
    const [uptimeResult] = await this.dataSource.query(`SHOW STATUS LIKE 'Uptime'`)
    const [connectionsResult] = await this.dataSource.query(`SHOW STATUS LIKE 'Threads_connected'`)
    const [maxConnectionsResult] = await this.dataSource.query(`SHOW VARIABLES LIKE 'max_connections'`)
    const [threadsResult] = await this.dataSource.query(`SHOW STATUS LIKE 'Threads_running'`)
    const [queriesResult] = await this.dataSource.query(`SHOW STATUS LIKE 'Questions'`)
    const [slowQueriesResult] = await this.dataSource.query(`SHOW STATUS LIKE 'Slow_queries'`)
    const [tableCountResult] = await this.dataSource.query(`
      SELECT COUNT(*) as count FROM information_schema.tables WHERE table_schema = DATABASE()
    `)

    const uptimeSeconds = Number(uptimeResult?.Value) || 0
    const days = Math.floor(uptimeSeconds / 86400)
    const hours = Math.floor((uptimeSeconds % 86400) / 3600)
    const minutes = Math.floor((uptimeSeconds % 3600) / 60)

    return {
      version: versionResult?.version || 'Unknown',
      uptime: `${days}天${hours}小时${minutes}分钟`,
      uptimeSeconds,
      connections: Number(connectionsResult?.Value) || 0,
      maxConnections: Number(maxConnectionsResult?.Value) || 0,
      threadsRunning: Number(threadsResult?.Value) || 0,
      queries: Number(queriesResult?.Value) || 0,
      slowQueries: Number(slowQueriesResult?.Value) || 0,
      tableCount: Number(tableCountResult?.count) || 0,
    }
  }

  // Redis 状态
  async getRedisInfo() {
    const info = await this.redis.info()
    const redisInfo = parseRedisInfo(info)
    const dbSize = await this.redis.dbsize()

    return {
      dbSize,
      commandStats: [
        { name: '命中成功', value: Number(redisInfo.keyspace_hits) || 0 },
        { name: '命中失败', value: Number(redisInfo.keyspace_misses) || 0 },
      ],
      info: {
        redis_version: redisInfo.redis_version,
        redis_mode: redisInfo.redis_mode,
        tcp_port: redisInfo.tcp_port,
        connected_clients: redisInfo.connected_clients,
        uptime_in_days: redisInfo.uptime_in_days,
        used_memory_human: redisInfo.used_memory_human,
        used_cpu_user_children: redisInfo.used_cpu_user_children,
        maxmemory_human: redisInfo.maxmemory_human || '0B',
        aof_enabled: redisInfo.aof_enabled,
        rdb_last_bgsave_status: redisInfo.rdb_last_bgsave_status,
        instantaneous_input_kbps: redisInfo.instantaneous_input_kbps,
        instantaneous_output_kbps: redisInfo.instantaneous_output_kbps,
      },
    }
  }
}

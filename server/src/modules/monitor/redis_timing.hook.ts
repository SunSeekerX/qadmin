// Redis 慢命令检测：包装 ioredis 实例，超阈值打日志
import { Logger } from '@nestjs/common'
import { performance } from 'node:perf_hooks'

import { env } from 'src/common/env'

const logger = new Logger('Redis:slow')
const SLOW_THRESHOLD_MS = env.redisSlowThresholdMs
const SLOW_PIPELINE_TOTAL_MS = env.redisSlowPipelineTotalMs

// 需要监控的命令（排除 subscribe/psubscribe 等长连接命令）
const MONITORED_COMMANDS = new Set([
  'get', 'set', 'del', 'hget', 'hset', 'hgetall', 'hdel', 'hincrby', 'hincrbyfloat',
  'lpush', 'rpush', 'lrange', 'ltrim', 'llen',
  'sadd', 'srem', 'smembers', 'sismember', 'scard',
  'zadd', 'zrem', 'zrange', 'zrangebyscore', 'zcard',
  'eval', 'evalsha', 'expire', 'ttl', 'exists', 'keys', 'scan',
  'mget', 'mset', 'pipeline', 'multi',
])

// pipeline 命令追踪：exec() 期间 sendCommand 同步发出所有命令，用临时数组收集命令名
let activePipelineCmds: string[] | null = null

// 安装到 ioredis 实例上，覆盖 sendCommand 方法
export const installRedisTimingHook = (redis: any): void => {
  if (redis._perfHooked) return
  redis._perfHooked = true

  const originalSendCommand = redis.sendCommand.bind(redis)
  redis.sendCommand = function (command: any, ...args: any[]) {
    const cmdName = command?.name?.toLowerCase()
    if (!cmdName || !MONITORED_COMMANDS.has(cmdName)) {
      return originalSendCommand(command, ...args)
    }

    // pipeline 内命令：记录命令名供 exec hook 聚合，跳过逐条计时
    if (command.pipelineIndex !== undefined) {
      if (activePipelineCmds) activePipelineCmds.push(cmdName)
      return originalSendCommand(command, ...args)
    }

    const start = performance.now()
    const result = originalSendCommand(command, ...args)

    if (result && typeof result.then === 'function') {
      result.then(() => {
        const elapsed = performance.now() - start
        if (elapsed > SLOW_THRESHOLD_MS) {
          const firstArg = command.args?.[0] ?? ''
          logger.warn(`${cmdName} ${String(firstArg).slice(0, 80)} ${elapsed.toFixed(1)}ms`)
        }
      }).catch(() => {})
    }
    return result
  }

  // pipeline 整批报一条：均摊延迟超阈值才报，附带命令组成
  const originalPipeline = redis.pipeline.bind(redis)
  redis.pipeline = function (...pipelineArgs: any[]) {
    const p = originalPipeline(...pipelineArgs)
    const originalExec = p.exec.bind(p)
    p.exec = function (...execArgs: any[]) {
      // exec() 内部同步调用 sendCommand 发出所有命令，收集命令名
      activePipelineCmds = []
      const start = performance.now()
      const result = originalExec(...execArgs)
      const trackedCmds = activePipelineCmds
      activePipelineCmds = null

      if (result && typeof result.then === 'function') {
        result.then((results: any) => {
          const count = Array.isArray(results) ? results.length : trackedCmds.length
          if (count === 0) return
          const elapsed = performance.now() - start
          const avg = elapsed / count
          // 双重判断：均摊超阈值（单条慢） OR 总耗时超绝对阈值（大批量卡业务）
          if (avg > SLOW_THRESHOLD_MS || elapsed > SLOW_PIPELINE_TOTAL_MS) {
            const counts = new Map<string, number>()
            for (const name of trackedCmds) counts.set(name, (counts.get(name) ?? 0) + 1)
            const composition = [...counts.entries()].map(([k, v]) => `${k}:${v}`).join(' ')
            logger.warn(`pipeline ${count} cmds ${elapsed.toFixed(1)}ms (avg ${avg.toFixed(1)}ms/cmd) [${composition}]`)
          }
        }).catch(() => {})
      }
      return result
    }
    return p
  }
}

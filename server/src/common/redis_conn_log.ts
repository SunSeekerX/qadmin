// 给任意 ioredis 连接挂连接事件日志(完整错误对象 + 非预期断线 + 恢复)
// ioredis 连接事件不跨连接透传: 主连接和每个 duplicate() 订阅连接都要各自挂一遍,
// 否则真正出问题的订阅 socket(采样总线/代理池/TLS 指纹等)看不到任何日志
// 不监听 close: 正常 disconnect()/quit() 关停也会触发 close, 会把每次重启/部署误报成断线;
// reconnecting 才是"非预期断线并重连"的干净信号(主动 disconnect 不触发它), 配合永不放弃的 retryStrategy 覆盖整段断线
// 已自带业务上下文 error 日志的连接传 { skipError: true }, 保留其业务日志, 这里只补 reconnecting/ready
import { Logger } from '@nestjs/common'
import Redis from 'ioredis'

export const attachRedisConnLog = (redis: Redis, label: string, opts?: { skipError?: boolean }): void => {
  if (!opts?.skipError) {
    redis.on('error', (e: Error) => { console.error(e); Logger.warn(`[${label}] 连接错误: ${e.message}`, 'Redis') })
  }
  redis.on('reconnecting', (delay: number) => Logger.warn(`[${label}] 连接断开, ${delay}ms 后重连`, 'Redis'))
  redis.on('ready', () => Logger.log(`[${label}] 连接就绪`, 'Redis'))
}

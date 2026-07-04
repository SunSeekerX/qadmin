import { Injectable, Logger, OnModuleInit, OnModuleDestroy } from '@nestjs/common'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'
import { randomBytes } from 'crypto'

import { WORKER_ID, WORKER_LANG } from 'src/common/worker'
import { attachRedisConnLog } from 'src/common/redis_conn_log'
import { DiagProfileKeys, DiagProfileKeyTTL } from 'src/modules/sys_redis_keys'
import { MonDiagnosticsService } from './mon_diagnostics.service'
import { MonWorkerRegistryService } from './mon_worker_registry.service'

const PROFILEABLE_LANGS = ['nestjs', 'go', 'rust']

@Injectable()
export class MonDiagProfileBusService implements OnModuleInit, OnModuleDestroy {
  private readonly logger = new Logger(MonDiagProfileBusService.name)
  private subClient: Redis | null = null

  constructor(
    @InjectRedis() private readonly redis: Redis,
    private readonly diagnostics: MonDiagnosticsService,
    private readonly workerRegistry: MonWorkerRegistryService,
  ) {}

  async onModuleInit() {
    this.subClient = this.redis.duplicate()
    this.subClient.on('error', e => this.logger.warn(`采样总线订阅连接错误: ${e.message}\n${e.stack || e.message}`))
    attachRedisConnLog(this.subClient, 'diagProfileBus', { skipError: true })
    await this.subClient.subscribe(DiagProfileKeys.cmdChannel)
    this.subClient.on('message', (channel, message) => {
      if (channel === DiagProfileKeys.cmdChannel) {
        this.handleCommand(message).catch(e => this.logger.error(e instanceof Error ? (e.stack || e.message) : String(e)))
      }
    })
    this.logger.log('CPU 采样指令总线已订阅')
  }

  async onModuleDestroy() {
    if (!this.subClient) return
    await this.subClient.unsubscribe(DiagProfileKeys.cmdChannel).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    this.subClient.disconnect()
    this.subClient = null
  }

  private async handleCommand(message: string) {
    const cmd = JSON.parse(message)
    if (!Array.isArray(cmd.targets) || !cmd.targets.includes(WORKER_ID)) return
    const seconds = Math.min(60, Math.max(1, Number(cmd.seconds) || 10))
    const top = Math.min(200, Math.max(1, Number(cmd.top) || 30))
    const result = await this.profileLocalSafe(seconds, top, !!cmd.raw)
    await this.redis.set(DiagProfileKeys.result(cmd.requestId, WORKER_ID), JSON.stringify(result), 'EX', DiagProfileKeyTTL.RESULT)
      .catch(e => this.logger.warn(`采样结果写回失败: ${e.message}\n${e.stack || e.message}`))
  }

  private async profileLocalSafe(seconds: number, top: number, raw: boolean) {
    try {
      return await this.diagnostics.runCpuProfile(seconds, top, raw)
    } catch (e: any) {
      this.logger.error(e instanceof Error ? (e.stack || e.message) : String(e))
      return { workerId: WORKER_ID, lang: WORKER_LANG, pid: process.pid, error: e.message || '采样失败' }
    }
  }

  async listWorkers() {
    return await this.workerRegistry.getWorkerList()
  }

  async dispatch(target: string | undefined, seconds: number, top: number, raw: boolean): Promise<any> {
    if (!target) return await this.diagnostics.runCpuProfile(seconds, top, raw)

    const workers = await this.workerRegistry.getWorkerList()

    if (target === 'all') {
      const profileable = workers.filter(w => PROFILEABLE_LANGS.includes(w.lang))
      const requestId = `${WORKER_ID}_${randomBytes(8).toString('hex')}`
      if (profileable.length) await this.publishCommand(requestId, profileable.map(w => w.id), seconds, top, raw)
      const results = await Promise.all(workers.map(w =>
        PROFILEABLE_LANGS.includes(w.lang)
          ? this.awaitResult(requestId, w.id, seconds)
          : Promise.resolve({ workerId: w.id, lang: w.lang, error: `${w.lang} 暂不支持采样` }),
      ))
      return { results }
    }

    const targetWorker = workers.find(w => w.id === target)
    if (!targetWorker) return { workerId: target, error: 'worker 不在线' }
    if (!PROFILEABLE_LANGS.includes(targetWorker.lang)) return { workerId: target, lang: targetWorker.lang, error: `${targetWorker.lang} 暂不支持采样` }
    const requestId = `${WORKER_ID}_${randomBytes(8).toString('hex')}`
    await this.publishCommand(requestId, [target], seconds, top, raw)
    return await this.awaitResult(requestId, target, seconds)
  }

  private async publishCommand(requestId: string, targets: string[], seconds: number, top: number, raw: boolean) {
    await this.redis.publish(DiagProfileKeys.cmdChannel, JSON.stringify({ requestId, targets, seconds, top, raw, wid: WORKER_ID }))
  }

  private async awaitResult(requestId: string, workerId: string, seconds: number): Promise<any> {
    const key = DiagProfileKeys.result(requestId, workerId)
    const deadline = Date.now() + seconds * 1000 + 10_000
    while (Date.now() < deadline) {
      const json = await this.redis.get(key)
      if (json) {
        await this.redis.del(key).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
        return JSON.parse(json)
      }
      await new Promise(r => setTimeout(r, 250))
    }
    return { workerId, error: 'worker 未响应（可能离线、繁忙或不支持采样）' }
  }
}

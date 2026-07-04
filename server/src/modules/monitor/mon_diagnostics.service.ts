import * as inspector from 'inspector'
import { performance } from 'perf_hooks'
import { randomBytes } from 'crypto'

import { Injectable, Logger, ConflictException, UnauthorizedException, NotFoundException } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { Repository } from 'typeorm'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'

import { env } from 'src/common/env'
import { WORKER_ID } from 'src/common/worker'
import { slowQueryCollector } from 'src/common/typeorm_slow_query_logger'
import { SysConfig } from 'src/modules/system/system.entities'
import { MonProcessMetricsService } from './mon_dashboard_process.service'

// 系统底座级性能诊断：CPU 采样 / 实时实测指标 / AI 诊断报告 / 诊断 Key 管理。
// 独立于 biz 层，只依赖进程自身能力与系统级服务（进程指标/慢查询收集器）。
@Injectable()
export class MonDiagnosticsService {
  private readonly logger = new Logger(MonDiagnosticsService.name)

  constructor(
    private readonly processMetrics: MonProcessMetricsService,
    @InjectRedis() private readonly redis: Redis,
    @InjectRepository(SysConfig) private readonly sysConfigRepo: Repository<SysConfig>,
  ) {}

  // ========== CPU Profile（按需采样）==========

  private cpuProfileRunning = false

  // 进程内连接 V8 inspector 采样 CPU profile（与 Chrome DevTools 同协议），零依赖，仅采样期间 ~1-5% 开销。
  // 返回函数级自身耗时占比 + 源码位置，可直接对照源码 grep；includeRaw 时附原始 .cpuprofile 供 Chrome DevTools 加载。
  async runCpuProfile(seconds: number, top: number, includeRaw: boolean) {
    if (this.cpuProfileRunning) throw new ConflictException('已有 CPU 采样进行中，请稍后再试')
    this.cpuProfileRunning = true
    const session = new inspector.Session()
    try {
      session.connect()
      const post = (method: string): Promise<any> => new Promise((resolve, reject) => session.post(method, (err, result) => err ? reject(err) : resolve(result)))
      await post('Profiler.enable')
      await post('Profiler.start')
      await new Promise(r => setTimeout(r, seconds * 1000))
      const { profile } = await post('Profiler.stop')
      const totalMs = Math.round((profile.endTime - profile.startTime) / 1000)
      // 样本总数以 V8 的 samples 数组为准（每个采样 tick 一个样本），缺失时退化为各 node hitCount 之和。
      // 百分比分母必须与展示的 totalSamples 同一基准，否则「样本数」与「占比」口径不一致会误导诊断。
      const totalSamples = profile.samples?.length ?? profile.nodes.reduce((sum: number, n: any) => sum + n.hitCount, 0)
      const denom = totalSamples || 1
      // 同一函数可能出现在多条调用路径（多个 node），按 函数+位置 合并自身耗时
      const special = { gcPct: 0, idlePct: 0, programPct: 0 }
      const merged = new Map<string, { hits: number; fn: string; loc: string }>()
      for (const node of profile.nodes) {
        if (!node.hitCount) continue
        const fn = node.callFrame.functionName
        const pct = node.hitCount / denom * 100
        if (fn === '(garbage collector)') { special.gcPct += pct; continue }
        if (fn === '(idle)') { special.idlePct += pct; continue }
        if (fn === '(program)') { special.programPct += pct; continue }
        const url = node.callFrame.url.replace(/^file:\/\//, '')
        const loc = url ? `${url}:${node.callFrame.lineNumber + 1}` : ''
        const key = `${fn}|${loc}`
        const item = merged.get(key) ?? merged.set(key, { hits: 0, fn: fn || '(anonymous)', loc }).get(key)!
        item.hits += node.hitCount
      }
      const round1 = (v: number) => Math.round(v * 10) / 10
      const hot = [...merged.values()].sort((a, b) => b.hits - a.hits).slice(0, top)
        .map(h => ({ pct: round1(h.hits / denom * 100), ms: Math.round(h.hits / denom * totalMs), fn: h.fn, loc: h.loc }))
      return {
        workerId: WORKER_ID, pid: process.pid, seconds, totalSamples, totalMs,
        special: { gcPct: round1(special.gcPct), idlePct: round1(special.idlePct), programPct: round1(special.programPct) },
        hot,
        note: 'pct=自身耗时占比(不含子调用)；多 worker 部署下本结果仅代表 workerId 这一个进程，重复请求可覆盖其他 worker',
        ...(includeRaw ? { raw: profile } : {}),
      }
    } finally {
      session.disconnect()
      this.cpuProfileRunning = false
    }
  }

  // ========== 实时运行指标（1 秒窗口实测）==========

  // cpuUsage/ELU 用独立基线现采现算，不依赖缓存
  async getRealtimeStats() {
    const cpuStart = process.cpuUsage()
    const eluStart = performance.eventLoopUtilization()
    const t0 = Date.now()
    await new Promise(r => setTimeout(r, 1000))
    const cpu = process.cpuUsage(cpuStart)
    const elu = performance.eventLoopUtilization(eluStart)
    const elapsed = Date.now() - t0
    const mem = process.memoryUsage()
    return {
      workerId: WORKER_ID,
      pid: process.pid,
      uptimeSec: Math.round(process.uptime()),
      // 进程真实 CPU 占用（单核 100% 为满）
      cpuPercent: Math.round((cpu.user + cpu.system) / 1000 / elapsed * 1000) / 10,
      // ELU 主线程忙碌比 0-1，>0.9 说明事件循环被同步代码占满（序列化/计算热点）
      eventLoopUtilization: Math.round(elu.utilization * 1000) / 1000,
      memory: { rss: mem.rss, heapUsed: mem.heapUsed, heapTotal: mem.heapTotal, external: mem.external },
    }
  }

  // ========== Redis 慢日志 ==========

  async getRedisSlowLog(count: number) {
    try {
      const raw: any[] = await this.redis.call('SLOWLOG', 'GET', String(count)) as any[]
      return raw.map((entry: any[]) => ({
        id: entry[0],
        timestamp: entry[1],
        durationUs: entry[2],
        command: Array.isArray(entry[3]) ? entry[3].join(' ') : String(entry[3]),
      }))
    } catch (e: any) {
      this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      this.logger.warn(`Redis SLOWLOG 获取失败: ${e.message}`)
      return []
    }
  }

  // ========== AI 诊断报告（一次拿全）==========

  async getAiReport() {
    const realtime = await this.getRealtimeStats()
    const metrics = await this.processMetrics.getMetrics()
    return {
      generatedAt: new Date().toISOString(),
      realtime,
      metrics,
      slowQueries: slowQueryCollector.getAll().slice(0, 20),
      redisSlowLog: await this.getRedisSlowLog(20),
      hint: 'cpuPercent/eventLoopUtilization 异常时，用 cpu-profile?seconds=10 采样定位函数级热点',
    }
  }

  // ========== AI 诊断 Key ==========

  private static readonly DIAG_KEY_CONFIG = 'mon_diag_api_key'

  async getDiagKey(): Promise<string | null> {
    const row = await this.sysConfigRepo.findOne({ where: { configKey: MonDiagnosticsService.DIAG_KEY_CONFIG } })
    return row?.configValue || null
  }

  async regenerateDiagKey(): Promise<string> {
    const key = 'diag_' + randomBytes(24).toString('hex')
    const now = new Date()
    const existing = await this.sysConfigRepo.findOne({ where: { configKey: MonDiagnosticsService.DIAG_KEY_CONFIG } })
    if (existing) {
      await this.sysConfigRepo.update({ configKey: MonDiagnosticsService.DIAG_KEY_CONFIG }, { configValue: key, updateTime: now })
    } else {
      await this.sysConfigRepo.insert({ configName: 'AI 诊断接口访问 Key', configKey: MonDiagnosticsService.DIAG_KEY_CONFIG, configValue: key, remark: '持有者可免登录访问 /api/monitor/diag/*', createTime: now, updateTime: now })
    }
    this.logger.log(`AI 诊断 Key 已${existing ? '重置' : '生成'}`)
    return key
  }

  async assertDiagKey(key: string | undefined): Promise<void> {
    // 公开通道默认关闭(env)，未开启时对外不暴露端点存在(404)
    if (!env.monDiagPublicEnabled) throw new NotFoundException()
    const expected = await this.getDiagKey()
    if (!expected || !key || key !== expected) throw new UnauthorizedException('诊断 Key 无效或未配置')
  }
}

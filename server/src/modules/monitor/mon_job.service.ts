/*
https://docs.nestjs.com/providers#services
*/

import { Injectable, Logger } from '@nestjs/common'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { InjectRepository } from '@nestjs/typeorm'
import { setImmediate } from 'timers'
import Redis from 'ioredis'
import { CronExpressionParser } from 'cron-parser'

import { bizDateRangeWhere, env } from 'src/common/env'
import { FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import { DistributedLockService } from 'src/shared/distributed_lock.service'
import * as tenantContext from 'src/common/tenant_context'
import { TenantService } from 'src/modules/system/sys_tenant.service'
import { CronKeys } from 'src/modules/sys_redis_keys'
import * as dtos from './monitor.dto'
import { MonJob, MonJobLog } from './monitor.entities'

@Injectable()
export class JobService {
  private static readonly WINDOW_LOCK_TTL_MS = 90_000
  private static readonly RUN_LOCK_TTL_MS = 3_600_000
  // handler 注册表：invoke_target(命名 key) -> 执行函数。各后端各自实现同名 handler，未注册的 handler 本端跳过
  private handlers = new Map<string, () => Promise<void>>()
  private timer: NodeJS.Timeout
  private readonly logger = new Logger(JobService.name)

  constructor(
    @InjectRepository(MonJob) private readonly jobRepository: Repository<MonJob>,
    @InjectRepository(MonJobLog)
    private readonly jobLogRepository: Repository<MonJobLog>,
    @InjectRedis() private readonly redis: Redis,
    private readonly lockService: DistributedLockService,
    private readonly tenantService: TenantService,
  ) {}

  onModuleInit() {
    // 登记内置 demo handler（移植旧 JobService.ceshi，纯演示无副作用）
    this.handlers.set('demo', async () => {
      this.logger.log(`demo 定时任务执行 ${new Date().toISOString()}`)
      await new Promise((resolve) => setTimeout(resolve, 10 * 1000))
    })
    // 纯 setInterval 每 60s tick；分布式锁去重，每个 PM2 worker 都跑也只执行一次
    if (env.disableCron) return
    this.timer = setInterval(() => this.tick().catch((e) => this.logger.error(e instanceof Error ? (e.stack || e.message) : String(e))), 60_000)
  }

  onModuleDestroy() {
    if (this.timer) clearInterval(this.timer)
  }

  /* 新增任务 */
  async addJob(reqAddJob: dtos.ReqAddMonJobDto) {
    this.analysisinvokeTarget(reqAddJob as MonJob)
    ;(reqAddJob as any).createTime = (reqAddJob as any).updateTime = new Date()
    await this.jobRepository.save(reqAddJob)
  }

  /* 编辑任务 */
  async updataJob(job: MonJob) {
    this.analysisinvokeTarget(job)
    job.updateTime = new Date()
    await this.jobRepository.save(job)
  }

  /* 分页查询任务列表 */
  async jobList(reqJobListDto: dtos.ReqMonJobListDto): Promise<PaginatedDto<MonJob>> {
    const where: FindOptionsWhere<MonJob> = {}
    if (reqJobListDto.jobName) {
      where.jobName = Like(`%${reqJobListDto.jobName}%`)
    }
    if (reqJobListDto.jobGroup) {
      where.jobGroup = reqJobListDto.jobGroup
    }
    if (reqJobListDto.status) {
      where.status = reqJobListDto.status
    }
    const result = await this.jobRepository.findAndCount({
      where,
      order: { createTime: 1 },
      skip: reqJobListDto.skip,
      take: reqJobListDto.take,
    })
    return {
      rows: result[0],
      total: result[1],
    }
  }

  /* 通过id查询任务 */
  async oneJob(jobId: number): Promise<MonJob> {
    return this.jobRepository.findOneBy({ jobId })
  }

  /* 通过Id数组查询任务 */
  async findByIds(jobIdArr: number[]) {
    return await this.jobRepository.find({
      where: {
        jobId: In(jobIdArr),
      },
    })
  }

  /* 删除任务 */
  async deleteJob(jobIdArr: number[] | string[]) {
    return this.jobRepository.delete(jobIdArr)
  }

  /* 更改任务状态（仅持久化，下一次 tick 自动按新状态调度） */
  async changeStatus(reqChangStatusDto: dtos.ReqMonJobChangeStatusDto, updateBy: string) {
    await this.jobRepository
      .createQueryBuilder('job')
      .update()
      .set({
        status: reqChangStatusDto.status,
        updateBy,
        updateTime: new Date(),
      })
      .where({ jobId: reqChangStatusDto.jobId })
      .execute()
  }

  /* 添加任务日志记录 */
  async addJobLog(jobLog: MonJobLog) {
    return await this.jobLogRepository.save(jobLog)
  }

  /* 分页查询任务调度日志 */
  async jobLogList(reqJobLogList: dtos.ReqMonJobLogListDto): Promise<PaginatedDto<MonJobLog>> {
    const where: FindOptionsWhere<MonJobLog> = {}
    if (reqJobLogList.jobName) {
      where.jobName = Like(`%${reqJobLogList.jobName}%`)
    }
    if (reqJobLogList.jobGroup) {
      where.jobGroup = reqJobLogList.jobGroup
    }
    if (reqJobLogList.status) {
      where.status = reqJobLogList.status
    }
    if (reqJobLogList.params) {
      const range = bizDateRangeWhere(reqJobLogList.params.beginTime, reqJobLogList.params.endTime)
      if (range) where.createTime = range
    }
    const result = await this.jobLogRepository.findAndCount({
      where,
      order: { createTime: 1 },
      skip: reqJobLogList.skip,
      take: reqJobLogList.take,
    })
    return {
      rows: result[0],
      total: result[1],
    }
  }

  /* 删除任务日志 */
  async deleteJogLog(jobLogIdArr: string[] | number[]) {
    return await this.jobLogRepository.delete(jobLogIdArr)
  }

  /* 清空调度日志 */
  async cleanJobLog() {
    return await this.jobLogRepository.createQueryBuilder('jobLog').delete().execute()
  }

  // 每分钟 tick：到点的启用任务抢分布式锁，跨后端恰好执行一次
  async tick() {
    const now = Date.now()
    const currentMinute = Math.floor(now / 60000)
    const { rows } = await this.jobList(Object.assign(new dtos.ReqMonJobListDto(), { status: '0' }))
    for (const job of rows) {
      const dueBuckets = await this.dueMinuteBuckets(job.jobId, job.cronExpression, currentMinute, job.misfirePolicy ?? '3')
      if (!dueBuckets.length) continue
      const handler = this.handlers.get(job.invokeTarget)
      if (!handler) continue // 本端未实现该 handler，交给实现了的后端
      for (const bucket of dueBuckets) {
        // 锁 key = qadmin:lock:cron:{jobId}:{minuteBucket}，SET NX PX 90000，不释放靠 TTL 过期
        const lockKey = CronKeys.windowLock(job.jobId, bucket)
        const token = await this.lockService.tryAcquire(lockKey, JobService.WINDOW_LOCK_TTL_MS)
        if (!token) continue
        await this.runJob(job, handler)
      }
      await this.redis.set(CronKeys.lastTickMinute(job.jobId), String(currentMinute))
    }
  }

  // cron 归一化：Quartz 6/7 段去掉秒段取标准 5 段；'?' 换成 '*'
  normalizeCron(expr: string): string {
    const parts = expr.trim().split(/\s+/)
    const five = parts.length >= 6 ? parts.slice(1, 6) : parts
    return five.map((p) => (p === '?' ? '*' : p)).join(' ')
  }

  // 标准 5 段表达式在当前分钟是否到点（按 BIZ_TIMEZONE）
  isDue(expr5: string): boolean {
    const now = Date.now()
    const startOfMinute = now - (now % 60000)
    try {
      const interval = CronExpressionParser.parse(expr5, {
        currentDate: new Date(startOfMinute + 59_999),
        tz: env.bizTimezone,
      })
      return interval.prev().getTime() >= startOfMinute
    } catch (e) {
      this.logger.error(e instanceof Error ? (e.stack || e.message) : String(e))
      return false
    }
  }

  // 返回本轮应执行的 minute buckets：
  // 3=放弃执行，仅当前分钟；2=执行一次，若存在漏跑仅补最近一个；1=立即执行，补齐上轮 tick 后所有漏跑窗口
  async dueMinuteBuckets(jobId: number, expr: string, currentMinute: number, misfirePolicy: string): Promise<number[]> {
    const expr5 = this.normalizeCron(expr)
    const stored = await this.redis.get(CronKeys.lastTickMinute(jobId))
    const lastTickMinute = stored !== null && /^\d+$/.test(stored) ? Number(stored) : null
    const startMinute = lastTickMinute === null ? currentMinute : Math.max(lastTickMinute + 1, 0)
    const missed: number[] = []
    for (let bucket = startMinute; bucket < currentMinute; bucket++) {
      const dt = new Date(bucket * 60000 + 59_999)
      try {
        if (this.isDueAt(expr5, dt)) {
          missed.push(bucket)
        }
      } catch (e) {
        this.logger.error(e instanceof Error ? (e.stack || e.message) : String(e))
        return []
      }
    }
    const currentDue = this.isDueAt(expr5, new Date(currentMinute * 60000 + 59_999))
    if (misfirePolicy === '1') return [...missed, ...(currentDue ? [currentMinute] : [])]
    if (misfirePolicy === '2') return missed.length ? [missed[missed.length - 1]] : (currentDue ? [currentMinute] : [])
    return currentDue ? [currentMinute] : []
  }

  private isDueAt(expr5: string, at: Date): boolean {
    const startOfMinute = at.getTime() - (at.getTime() % 60000)
    const interval = CronExpressionParser.parse(expr5, {
      currentDate: new Date(startOfMinute + 59_999),
      tz: env.bizTimezone,
    })
    return interval.prev().getTime() >= startOfMinute
  }

  // 执行任务并记录调度日志
  async runJob(job: MonJob, handler: () => Promise<void>): Promise<boolean> {
    const jobLog = new MonJobLog()
    jobLog.jobName = job.jobName
    jobLog.jobGroup = job.jobGroup
    jobLog.invokeTarget = job.invokeTarget
    jobLog.createTime = new Date()
    const execute = async () => {
      if (job.tenantScope === '1' && tenantContext.isEnabled()) {
        const tenantIds = await this.tenantService.getTenantIdList()
        for (const tenantId of tenantIds) await tenantContext.runWithTenant(tenantId, handler)
      } else {
        await tenantContext.runIgnore(handler)
      }
    }
    try {
      if (job.tenantScope === '1' && tenantContext.isEnabled()) {
        await execute()
      } else if (job.concurrent === '1') {
        const runLockKey = CronKeys.runLock(job.jobId)
        const ran = await this.lockService.withLock(runLockKey, execute, JobService.RUN_LOCK_TTL_MS)
        if (ran === null) return false
      } else {
        setImmediate(() => {
          tenantContext.runIgnore(() => execute().catch((e) => this.logger.error(e instanceof Error ? (e.stack || e.message) : String(e))))
        })
      }
      jobLog.jobMessage = '执行成功'
      jobLog.status = '0'
    } catch (e) {
      this.logger.error(e instanceof Error ? (e.stack || e.message) : String(e))
      jobLog.jobMessage = '执行失败了'
      jobLog.exceptionInfo = e instanceof ApiException ? e.getResponse().toString() : e.message
      jobLog.status = '1'
    }
    await this.addJobLog(jobLog)
    return true
  }

  /* 直接执行一次（用户手动触发，不抢锁） */
  async once(job: MonJob) {
    const handler = this.handlers.get(job.invokeTarget)
    if (!handler) throw new ApiException('该任务的 handler 未注册，无法执行')
    const executed = await this.runJob(job, handler)
    if (!executed) throw new ApiException('任务仍在运行，已按禁止并发策略跳过')
  }

  // 校验 invoke_target 是已注册的 handler key（新增/编辑保存时校验）
  analysisinvokeTarget(job: MonJob) {
    if (!this.handlers.has(job.invokeTarget)) {
      throw new ApiException('调用目标未注册: ' + job.invokeTarget)
    }
  }
}

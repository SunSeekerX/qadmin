import { startHttpRequestLog } from 'src/common/http_error_log'
import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable, Inject, NestInterceptor, ExecutionContext, CallHandler, StreamableFile, HttpException, Logger } from '@nestjs/common'
import { Reflector } from '@nestjs/core'
import { concat, Observable } from 'rxjs'
import { tap, map } from 'rxjs/operators'
import { Request, Response } from 'express'
import { performance } from 'node:perf_hooks'

import { SharedService } from 'src/shared/shared.service'
import { AUDIT_LOG_SINK, type AuditLogSink, type OperLogRecord } from './audit_log_sink'
import { AdminKeys } from './sys_redis_keys'
import { DateTime } from './libs'
import * as constants from './constants'
import { AjaxResult, ApiException } from './types'
import { LogOption, DeptOrUserAlias } from './decorators'
import { AllExceptionsFilter } from './filter'
import { scrubSensitiveData } from './log_scrub'
import { logTrace } from './request_trace'
import { resolveAccessLogLevel } from './access_log_level'
import {
  briefInterceptorAccessCols,
  formatBriefAccessMessage,
  isCompactLogMode,
} from './http_logger'

// 高频轮询端点的 200 access 行豁免清单（跨后端契约：其余后端须与此清单逐字一致，路径一律不含 API 前缀）
const HIGH_FREQUENCY_POLL_PATHS = [
  '/check-captcha-required',
  '/monitor/dashboard',
  '/system/notify/message/unread-count',
]

const isHighFrequencyPollPath = (reqPath: string): boolean =>
  HIGH_FREQUENCY_POLL_PATHS.some((path) => reqPath.endsWith(path))

// ========== LogInterceptor ==========

@Injectable()
export class LogInterceptor implements NestInterceptor {
  private readonly ctxPrefix: string = LogInterceptor.name
  private readonly logger: Logger = new Logger(this.ctxPrefix)

  public intercept(context: ExecutionContext, call$: CallHandler): Observable<any> {
    const startTime = performance.now()
    if (isCompactLogMode()) startHttpRequestLog(context.switchToHttp().getRequest<Request>(), startTime)
    return call$.handle().pipe(
      tap({
        next: (val: any): void => {
          this.logNext(val, context, startTime)
        },
        error: (err: Error): void => {
          this.logError(err, context, startTime)
        },
      }),
    )
  }

  // access 行输出：级别一律走 resolveAccessLogLevel 单一判据，禁止在此内联比较状态码
  // [人工决策-2026-08-05 10:52:31] logNext 原先一律 logger.log，于是 handler 里 res.status(4xx) 后正常返回的
  // 请求落 LOG 级混进 app 日志，而抛异常的同一状态码走 logError 分级——同一个 403 走哪条链决定它的级别，
  // 是实现细节泄漏而非级别语义。两条链现已统一到同一张表
  private writeAccessLine(status: number, message: string): void {
    const level = resolveAccessLogLevel(status)
    if (level === 'error') this.logger.error(message)
    else if (level === 'warn') this.logger.warn(message)
    else this.logger.log(message)
  }

  // 行格式对齐 llysc：status | METHOD url | Controller.handler | ms | ip
  private logNext(body: any, context: ExecutionContext, startTime: number): void {
    const req: Request = context.switchToHttp().getRequest<Request>()
    const res: Response = context.switchToHttp().getResponse<Response>()
    const { method, originalUrl, ip } = req
    const { statusCode } = res
    const ms = (performance.now() - startTime).toFixed(1)
    const controller = context.getClass().name
    const handler = context.getHandler().name

    // 高频轮询端点只豁免 200：异常照记（判据在此，access_log_skip 只回答「是不是高频轮询」）
    if (statusCode < 400 && isHighFrequencyPollPath(req.path)) return
    const msg = isCompactLogMode()
      ? formatBriefAccessMessage(statusCode, method, originalUrl, ` | ${ms}ms | ${ip}${logTrace(res)}`, briefInterceptorAccessCols())
      : `${statusCode} | ${method} ${originalUrl} | ${controller}.${handler} | ${ms}ms | ${ip}${logTrace(res)}`
    this.writeAccessLine(statusCode, msg)
  }

  private logError(error: Error, context: ExecutionContext, startTime: number): void {
    if (isCompactLogMode()) return
    const req: Request = context.switchToHttp().getRequest<Request>()
    const res: Response = context.switchToHttp().getResponse<Response>()
    const { method, originalUrl, ip } = req
    const ms = (performance.now() - startTime).toFixed(1)
    const route = `${context.getClass().name}.${context.getHandler().name}`
    const trace = logTrace(res)
    const formatErrAccess = (code: number): string => `${code} | ${method} ${originalUrl} | ${route} | ${ms}ms | ${ip}${trace}`

    if (error instanceof HttpException) {
      this.writeAccessLine(error.getStatus(), formatErrAccess(error.getStatus()))
      return
    }
    // 非 HttpException：带 status/statusCode 的按其分级，否则一律当 500（真·内部 bug，恒 error）
    const errStatus = Number((error as { status?: number; statusCode?: number }).status ?? (error as { statusCode?: number }).statusCode)
    if (Number.isFinite(errStatus) && errStatus >= 400) {
      this.writeAccessLine(errStatus, formatErrAccess(errStatus))
    } else {
      // 必须带堆栈：这是全局异常兜底出口，能走到这里说明是没被任何业务分支识别的 bug，
      // 只有 message 的 500 行（如 "Cannot read properties of undefined"）无法定位到代码
      console.error(error)
      this.logger.error(`500 | ${method} ${originalUrl} | ${route} | ${ms}ms | ${ip}${trace} | ${error.message}`)
    }
  }
}

// ========== OperationLogInterceptor ==========

@Injectable()
export class OperationLogInterceptor implements NestInterceptor {
  constructor(
    private readonly reflector: Reflector,
    @InjectRedis() private readonly redis: Redis,
    @Inject(AUDIT_LOG_SINK) private readonly logService: AuditLogSink,
    private readonly sharedService: SharedService,
  ) {}
  intercept(context: ExecutionContext, next: CallHandler): Observable<any> {
    return next.handle().pipe(
      tap({
        next: (data) => {
          return this.log(context, data)
        },
        error: (e) => {
          const allExceptionsFilter = new AllExceptionsFilter()
          const { result } = allExceptionsFilter.errorResult(e)
          return this.log(context, result)
        },
      }),
    )
  }

  /* 记录操作日志 */
  async log(context: ExecutionContext, data: AjaxResult) {
    const logOption = this.reflector.get<LogOption>(constants.LOG_KEY_METADATA, context.getHandler())
    if (!logOption) return
    const request = context.switchToHttp().getRequest()
    const method = request.method.toUpperCase()
    const className = context.getClass().name
    const handlerName = context.getHandler().name
    const operLog: OperLogRecord = {
      /* 模块标题 */
      title: logOption.title,
      /* 业务类型 */
      businessType: logOption.businessType,
      /* 请求方式 */
      requestMethod: method,
      /* 方法名称 */
      method: `${className}.${handlerName}()`,
    }
    if (request.user) {
      /* 操作人员+部门名称（pipeline 1 RTT） */
      const userId = request.user.userId
      const pipeline = this.redis.pipeline()
      pipeline.get(AdminKeys.name(userId))
      pipeline.get(AdminKeys.deptName(userId))
      const results = await pipeline.exec()
      operLog.operName = (results[0][1] as string) ?? '未知'
      operLog.deptName = (results[1][1] as string) ?? ''
      /* 请求url */
      operLog.operUrl = request.url
      /* 请求ip */
      operLog.operIp = this.sharedService.getReqIP(request)
      /* 请求地址 */
      operLog.operLocation = await this.sharedService.getLocation(operLog.operIp)
      /* 请求参数 */
      if (logOption.isSaveRequestData) {
        const data = {
          params: scrubSensitiveData(request.params),
          query: scrubSensitiveData(request.query),
          body: scrubSensitiveData(request.body),
        }
        operLog.operParam = JSON.stringify(data)
      }
      /* 成功的请求 */
      if ((data && data.code === 200) || data instanceof StreamableFile) {
        //如果是流，都算成功
        operLog.status = 0
      } else {
        //失败的请求
        operLog.status = 1
        operLog.errorMsg = data && data.msg
      }
      /* 记录返回值 */
      if (logOption.isSaveResponseData) {
        operLog.jsonResult = JSON.stringify(data)
      }
      // 请求时间
      operLog.operTime = DateTime.now().toFormat("yyyy-MM-dd'T'HH:mm:ss")
      return this.logService.addOperLog(operLog)
    }
  }
}

// 解析 Redis 中缓存的 dept_id：兼容缺失(null)、空串("")、非正整数("0")，统一视为无部门
export function parseValidDeptId(raw: string | null | undefined): number | null {
  if (raw === null || raw === undefined) return null
  const trimmed = raw.trim()
  if (!/^\d+$/.test(trimmed)) return null
  const deptId = Number(trimmed)
  return Number.isSafeInteger(deptId) && deptId > 0 ? deptId : null
}

// ========== DataScopeInterceptor ==========

@Injectable()
export class DataScopeInterceptor implements NestInterceptor {
  constructor(private readonly reflector: Reflector, @InjectRedis() private readonly redis: Redis) {}
  intercept(context: ExecutionContext, next: CallHandler): Observable<any> {
    const aliaObj: DeptOrUserAlias = this.reflector.get(constants.DATASCOPE_KEY_METADATA, context.getHandler())
    if (aliaObj) {
      const request = context.switchToHttp().getRequest()
      return concat(this.setDataScope(request, aliaObj), next.handle())
    } else {
      return next.handle()
    }
  }

  /* 获取数据权限 */
  async setDataScope(request, aliaObj: DeptOrUserAlias) {
    const { userId } = request.user
    // alias 白名单校验（防 SQL 注入）
    const aliasPattern = /^[a-z][a-z0-9_]*$/i
    if (!aliasPattern.test(aliaObj.deptAlias) || !aliasPattern.test(aliaObj.userAlias)) {
      throw new ApiException('非法参数', 400)
    }
    let sqlString = ''
    /* 如果是超级管理员 ，就具备所有权限 */
    const rolesRaw = await this.redis.get(AdminKeys.roles(userId))
    if (rolesRaw === null) throw new ApiException('登录状态已过期', 401)
    const roleArr: Array<{ roleKey?: string; dataScope?: string; roleId?: number }> = JSON.parse(rolesRaw)
    if (roleArr.some((role) => role.roleKey === 'admin')) {
      request.dataScope = ''
      return
    } else {
      // 无部门用户在 Go/Rust 登录时可能不写 dept_id 键，或写空串；会话有效性已由上面 rolesRaw 校验，此处不得误报 401
      const userDeptId = await this.redis.get(AdminKeys.deptId(userId))
      const deptId = parseValidDeptId(userDeptId)
      const hasDept = deptId !== null
      for (let index = 0; index < roleArr.length; index++) {
        const role = roleArr[index]
        const dataScope = role.dataScope
        if (dataScope == '1') {
          //全部数据权限
          sqlString = ''
          return
        } else if (dataScope == '2') {
          //自定义数据权限
          sqlString += ` OR ${aliaObj.deptAlias}.dept_id IN ( SELECT dept_id FROM sys_role_dept WHERE role_id = ${role.roleId} )`
        } else if (dataScope == '3') {
          //本部门数据权限（无部门用户降级为仅本人）
          if (hasDept) sqlString += ` OR ${aliaObj.deptAlias}.dept_id = ${deptId}`
          else sqlString += ` OR ${aliaObj.userAlias}.user_id = ${userId}`
        } else if (dataScope == '4') {
          //本部门及以下数据权限（无部门用户降级为仅本人）
          if (hasDept) sqlString += ` OR ${aliaObj.deptAlias}.dept_id IN ( SELECT dept_id FROM sys_dept WHERE concat('.',mpath) like '%.${deptId}.%')`
          else sqlString += ` OR ${aliaObj.userAlias}.user_id = ${userId}`
        } else if (dataScope == '5') {
          //仅本人数据权限
          sqlString += ` OR ${aliaObj.userAlias}.user_id = ${userId}`
        }
      }
    }
    // fail-closed: 非 admin 且无任何数据权限规则时，只能看自己的数据
    if (!sqlString) {
      sqlString = ` OR ${aliaObj.userAlias}.user_id = ${userId}`
    }
    request.dataScope = '(' + sqlString.substring(4) + ')'
  }
}

// ========== ResponseTransformInterceptor ==========

@Injectable()
export class ReponseTransformInterceptor implements NestInterceptor {
  constructor(private readonly reflector: Reflector) {}

  intercept(context: ExecutionContext, next: CallHandler): Observable<any> {
    return next.handle().pipe(
      map((data) => {
        // getHandler 值将覆盖 getClass上面的值
        const keep = this.reflector.getAllAndOverride<boolean>(constants.KEEP_KEY, [context.getHandler(), context.getClass()])
        if (keep) return data
        const response = context.switchToHttp().getResponse()
        response.header('Content-Type', 'application/json; charset=utf-8')
        return AjaxResult.success(data)
      }),
    )
  }
}

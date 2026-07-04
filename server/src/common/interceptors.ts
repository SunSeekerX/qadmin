import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable, NestInterceptor, ExecutionContext, CallHandler, StreamableFile, HttpException, HttpStatus, Logger } from '@nestjs/common'
import { Reflector } from '@nestjs/core'
import { concat, Observable } from 'rxjs'
import { tap, map } from 'rxjs/operators'
import { Request, Response } from 'express'
import { performance } from 'node:perf_hooks'

import { MonOperLog } from 'src/modules/monitor/monitor.entities'
import { LogService } from 'src/modules/monitor/mon_log.service'
import { SharedService } from 'src/shared/shared.service'
import { SysRole } from 'src/modules/system/system.entities'
import { AdminKeys } from 'src/modules/sys_redis_keys'
import { DateTime } from './libs'
import * as constants from './constants'
import { AjaxResult, ApiException } from './types'
import { LogOption, DeptOrUserAlias } from './decorators'
import { AllExceptionsFilter } from './filter'
import { scrubSensitiveData } from './log_scrub'

// ========== LogInterceptor ==========

@Injectable()
export class LogInterceptor implements NestInterceptor {
  private readonly ctxPrefix: string = LogInterceptor.name
  private readonly logger: Logger = new Logger(this.ctxPrefix)

  public intercept(context: ExecutionContext, call$: CallHandler): Observable<any> {
    const startTime = performance.now()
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

  // 行格式对齐 llysc：status | METHOD url | Controller.handler | ms | ip
  private logNext(body: any, context: ExecutionContext, startTime: number): void {
    const req: Request = context.switchToHttp().getRequest<Request>()
    const res: Response = context.switchToHttp().getResponse<Response>()
    const { method, originalUrl, ip } = req
    const { statusCode } = res
    const ms = (performance.now() - startTime).toFixed(1)
    const controller = context.getClass().name
    const handler = context.getHandler().name

    this.logger.log(`${statusCode} | ${method} ${originalUrl} | ${controller}.${handler} | ${ms}ms | ${ip}`)
  }

  private logError(error: Error, context: ExecutionContext, startTime: number): void {
    const req: Request = context.switchToHttp().getRequest<Request>()
    const { method, originalUrl, ip } = req
    const ms = (performance.now() - startTime).toFixed(1)
    const route = `${context.getClass().name}.${context.getHandler().name}`

    if (error instanceof HttpException) {
      const statusCode: number = error.getStatus()
      if (statusCode >= HttpStatus.INTERNAL_SERVER_ERROR) {
        this.logger.error(`${statusCode} | ${method} ${originalUrl} | ${route} | ${ms}ms | ${ip}`)
      } else {
        this.logger.warn(`${statusCode} | ${method} ${originalUrl} | ${route} | ${ms}ms | ${ip}`)
      }
    } else {
      const errStatus = Number((error as { status?: number; statusCode?: number }).status ?? (error as { statusCode?: number }).statusCode)
      if (errStatus >= HttpStatus.BAD_REQUEST && errStatus < HttpStatus.INTERNAL_SERVER_ERROR) {
        this.logger.warn(`${errStatus} | ${method} ${originalUrl} | ${route} | ${ms}ms | ${ip}`)
      } else {
        this.logger.error(`500 | ${method} ${originalUrl} | ${route} | ${ms}ms | ${ip} | ${error.message}`)
      }
    }
  }
}

// ========== OperationLogInterceptor ==========

@Injectable()
export class OperationLogInterceptor implements NestInterceptor {
  constructor(
    private readonly reflector: Reflector,
    @InjectRedis() private readonly redis: Redis,
    private readonly logService: LogService,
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
    const operLog = new MonOperLog()
    /* 模块标题 */
    operLog.title = logOption.title
    /* 业务类型 */
    operLog.businessType = logOption.businessType
    /* 请求方式 */
    operLog.requestMethod = method
    /* 方法名称 */
    operLog.method = `${className}.${handlerName}()`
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
    const roleArr: SysRole[] = JSON.parse(rolesRaw)
    if (!roleArr.map((role) => role.roleKey).includes('admin')) {
      const userDeptId = await this.redis.get(AdminKeys.deptId(userId))
      if (userDeptId === null) throw new ApiException('登录状态已过期', 401)
      const deptId = Number(userDeptId)
      const hasDept = Number.isFinite(deptId)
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

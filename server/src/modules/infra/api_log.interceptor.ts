import { Injectable, Logger, NestInterceptor, ExecutionContext, CallHandler } from '@nestjs/common'
import { Observable } from 'rxjs'
import { tap } from 'rxjs/operators'
import { performance } from 'node:perf_hooks'

import { env } from 'src/common/env'
import { AllExceptionsFilter } from 'src/common/filter'
import { scrubSensitiveData } from 'src/common/log_scrub'
import { SharedService } from 'src/shared/shared.service'
import { ApiLogService } from './api_log.service'
import { InfraApiAccessLog, InfraApiErrorLog } from './infra.entities'

// API 访问日志拦截器：每个请求异步记录访问日志，服务端异常额外记录错误日志
// 热路径，写入一律 fire-and-forget；可用 API_ACCESS_LOG_ENABLE=false 关闭
@Injectable()
export class ApiAccessLogInterceptor implements NestInterceptor {
  private readonly logger = new Logger(ApiAccessLogInterceptor.name)

  constructor(
    private readonly apiLogService: ApiLogService,
    private readonly sharedService: SharedService,
  ) {}

  intercept(context: ExecutionContext, next: CallHandler): Observable<any> {
    if (!env.apiAccessLogEnable) return next.handle()
    const request = context.switchToHttp().getRequest()
    const start = performance.now()
    return next.handle().pipe(
      tap({
        next: (data) => this.record(context, request, start, data, null),
        error: (err) => this.record(context, request, start, null, err),
      }),
    )
  }

  private record(context: ExecutionContext, request: any, start: number, data: any, err: any) {
    try {
      const response = context.switchToHttp().getResponse()
      const userId = request.user?.userId ?? 0
      const params = JSON.stringify({ params: scrubSensitiveData(request.params), query: scrubSensitiveData(request.query), body: scrubSensitiveData(request.body) }).slice(0, 60000)
      const access = new InfraApiAccessLog()
      access.userId = userId
      access.requestMethod = request.method
      access.requestUrl = (request.originalUrl || request.url || '').slice(0, 255)
      access.requestParams = params
      access.userIp = this.sharedService.getReqIP(request)
      access.userAgent = (request.headers['user-agent'] || '').slice(0, 512)
      access.duration = Math.round(performance.now() - start)
      access.createTime = new Date()
      if (err) {
        const { status, result } = new AllExceptionsFilter().errorResult(err)
        access.status = status
        access.resultCode = result.code
        access.resultMsg = String(result.msg ?? '').slice(0, 512)
      } else {
        access.status = response.statusCode
        access.resultCode = data?.code ?? 200
        access.resultMsg = String(data?.msg ?? '').slice(0, 512)
      }
      this.apiLogService.addAccessLog(access).catch((e) => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))

      // 仅服务端异常写错误日志（业务 ApiException 属预期，不算错误）
      if (err && access.status >= 500) {
        const error = new InfraApiErrorLog()
        error.userId = userId
        error.requestMethod = request.method
        error.requestUrl = access.requestUrl
        error.requestParams = params
        error.userIp = access.userIp
        error.userAgent = access.userAgent
        error.exceptionName = err?.name || 'Error'
        error.exceptionMessage = String(err?.message ?? err).slice(0, 60000)
        error.exceptionStackTrace = String(err?.stack ?? '').slice(0, 60000)
        error.processStatus = '0'
        error.createTime = new Date()
        this.apiLogService.addErrorLog(error).catch((e) => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
      }
    } catch (e) {
      this.logger.error(e instanceof Error ? (e.stack || e.message) : String(e))
    }
  }
}

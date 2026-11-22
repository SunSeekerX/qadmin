import { Injectable, NestInterceptor, ExecutionContext, CallHandler } from '@nestjs/common'
import { Observable, tap } from 'rxjs'
import { performance } from 'node:perf_hooks'

import { recordApiError } from 'src/common/api_log_context'

// 完成与中断由入口中间件采集;此处只补充 HTTP 200 中的业务失败.
@Injectable()
export class ApiObservabilityInterceptor implements NestInterceptor {
  intercept(context: ExecutionContext, next: CallHandler): Observable<unknown> {
    if (context.getType() !== 'http') return next.handle()
    const request = context.switchToHttp().getRequest()
    const response = context.switchToHttp().getResponse()
    const startedAt = performance.now()
    return next.handle().pipe(tap((data) => {
      const result = Number.isInteger(data?.data?.code) ? data.data : data
      if (Number.isInteger(result?.code) && result.code >= 400) {
        recordApiError({
          timestamp: Date.now(), method: request.method, path: request.originalUrl ?? request.url,
          route: request.route?.path, statusCode: response.statusCode, businessCode: result.code,
          duration: Math.round(performance.now() - startedAt), ip: request.ip,
          userAgent: request.get('user-agent'), traceId: response.locals._traceId,
          clientRequestId: request.get('x-client-request-id'), errorType: 'business_error',
          message: String(result.msg ?? result.message ?? ''),
        })
      }
    }))
  }
}

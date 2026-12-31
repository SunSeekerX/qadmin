import { isCompactLogMode } from './http_logger'
import { logCompactHttpError } from './http_error_log'
import { ExceptionFilter, Catch, ArgumentsHost, HttpException, HttpStatus, Logger } from '@nestjs/common'

import { env } from './env'
import { AjaxResult } from './types'
import { ApiException } from './types'
import { ClickHouseUnavailableException } from './types'

type ApiErrorFilterSink = (input: { request: any; response: any; statusCode: number; businessCode: number; error: unknown }) => void
let apiErrorFilterSink: ApiErrorFilterSink | null = null
export const setApiErrorFilterSink = (sink: ApiErrorFilterSink | null): void => { apiErrorFilterSink = sink }


@Catch()
export class AllExceptionsFilter implements ExceptionFilter {
  private static readonly logger = new Logger('ExceptionFilter')

  catch(exception: unknown, host: ArgumentsHost) {
    const ctx = host.switchToHttp()
    const response = ctx.getResponse()
    const { status, result } = this.errorResult(exception)
    if (isCompactLogMode()) logCompactHttpError(ctx.getRequest(), response, exception, status)
    try { apiErrorFilterSink?.({request:ctx.getRequest(),response,statusCode:status,businessCode:result.code,error:exception}) } catch(error) { console.error(error) }
    if (response.headersSent) return
    if (!isCompactLogMode() && status >= 500) {
      AllExceptionsFilter.logger.error(exception instanceof Error ? `${status} ${result.msg}\n${exception.stack || exception.message}` : `${status} ${result.msg}`)
    }
    response.header('Content-Type', 'application/json; charset=utf-8')
    response.status(status).json(result)
  }

  errorResult(exception: unknown) {
    if (exception instanceof ClickHouseUnavailableException) {
      return { status: 503, result: AjaxResult.error(exception.message, 503) }
    }

    const parserStatus = Number((exception as any)?.status)
    const status = exception instanceof HttpException ? exception.getStatus() : parserStatus >= 400 && parserStatus < 500 ? parserStatus : HttpStatus.INTERNAL_SERVER_ERROR

    const code = exception instanceof ApiException ? (exception as ApiException).getErrCode() : status
    const errCode = exception instanceof ApiException ? (exception as ApiException).getBizCode() : undefined

    let message: string
    if (exception instanceof HttpException) {
      const response = exception.getResponse()
      message = (response as any).message ?? response
    } else {
      message = `${exception}`
    }
    // prod 500+ 不泄露内部信息
    if (!env.isDev && status >= 500) {
      message = '服务器内部错误'
    }
    return {
      status,
      result: AjaxResult.error(message, code, errCode),
    }
  }
}

import { HttpException } from '@nestjs/common'

// ========== AjaxResult ==========

export class AjaxResult {
  readonly code: number
  readonly msg: string
  readonly data?: any
  readonly errCode?: string

  constructor(code: number, msg: string, data?: any, errCode?: string) {
    this.code = code
    this.msg = msg
    if (data !== undefined && data !== null) this.data = data
    if (errCode) this.errCode = errCode
  }

  static success(data?: any, msg = 'Ok') {
    return new AjaxResult(200, msg, data)
  }

  static error(msg = 'Fail', code = 500, errCode?: string) {
    return new AjaxResult(code, msg, undefined, errCode)
  }
}

// ========== ApiException ==========

export class ApiException extends HttpException {
  private errCode: number
  // 对外语义错误码（语言无关，序列化到信封 errCode 字段，客户端可 key off 它）；统一注册见 common/i18n/error_code.ts
  private bizCode?: string
  constructor(msg: string, errCode?: number, bizCode?: string) {
    //权限问题一律使用401错误码
    if (errCode && errCode == 401) {
      super(msg, 200)
      this.errCode = 401
    } else {
      //其他异常一律使用500错误码
      super(msg, errCode ?? 200)
      this.errCode = errCode ?? 500
    }
    this.bizCode = bizCode
  }
  getErrCode(): number {
    return this.errCode
  }
  getBizCode(): string | undefined {
    return this.bizCode
  }
}

// ========== ClickHouseUnavailableException ==========

// ClickHouse(统计/分析)不可用: 查询失败/超时抛出。继承 Error(非 ApiException), 由 filter 映射为真实 HTTP 503,
// 让监控/上游代理/缓存按状态码识别失败, 不伪装成 HTTP 200/空/0
export class ClickHouseUnavailableException extends Error {
  constructor(msg = '统计数据暂不可用，请稍后重试') {
    super(msg)
    this.name = 'ClickHouseUnavailableException'
  }
}

// ========== LogicalEnum ==========

export enum LogicalEnum {
  /* 具备任意一个 */
  or = 0,

  /* 同时具备所有 */
  and = 1,
}

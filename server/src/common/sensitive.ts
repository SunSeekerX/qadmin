import { Injectable, NestInterceptor, ExecutionContext, CallHandler } from '@nestjs/common'
import { Observable } from 'rxjs'
import { map } from 'rxjs/operators'
import 'reflect-metadata'

// 数据脱敏，等价芋道 @Sensitive
// 在 DTO/实体字段标 @Sensitive(type)，响应出参时由 SensitiveInterceptor 递归自动打码

export enum SensitiveType {
  mobile = 'mobile',
  email = 'email',
  idCard = 'idCard',
  bankCard = 'bankCard',
  name = 'name',
  password = 'password',
  all = 'all',
}

const SENSITIVE_FIELDS = Symbol('sensitive:fields')

// 标记字段需脱敏，元数据挂在类构造器上
export const Sensitive = (type: SensitiveType = SensitiveType.all): PropertyDecorator => {
  return (target, propertyKey) => {
    const fields: Map<string, SensitiveType> = Reflect.getMetadata(SENSITIVE_FIELDS, target.constructor) || new Map()
    fields.set(propertyKey as string, type)
    Reflect.defineMetadata(SENSITIVE_FIELDS, fields, target.constructor)
  }
}

// 各类型打码规则
const maskRules: Record<SensitiveType, (v: string) => string> = {
  [SensitiveType.mobile]: (v) => v.replace(/(\d{3})\d{4}(\d{4})/, '$1****$2'),
  [SensitiveType.email]: (v) => v.replace(/(.{1,3}).*(@.*)/, '$1****$2'),
  [SensitiveType.idCard]: (v) => v.replace(/(\d{4})\d+(\d{4})/, '$1**********$2'),
  [SensitiveType.bankCard]: (v) => v.replace(/(\d{4})\d+(\d{4})/, '$1 **** **** $2'),
  [SensitiveType.name]: (v) => (v.length <= 1 ? v : v[0] + '*'.repeat(v.length - 1)),
  [SensitiveType.password]: () => '******',
  [SensitiveType.all]: (v) => '*'.repeat(Math.min(v.length, 8)),
}

const maskValue = (type: SensitiveType, value: string): string => {
  if (!value) return value
  const rule = maskRules[type] || maskRules[SensitiveType.all]
  return rule(String(value))
}

// 递归脱敏：数组逐项；对象按其类的 @Sensitive 元数据打码后再深入子属性；WeakSet 防循环引用
const desensitize = (data: any, seen = new WeakSet()): any => {
  if (data === null || data === undefined || typeof data !== 'object') return data
  // 跳过日期与二进制/流响应（文件下载等），避免遍历其内部
  if (data instanceof Date || Buffer.isBuffer(data) || typeof data.pipe === 'function' || typeof data.getStream === 'function') return data
  if (seen.has(data)) return data
  seen.add(data)
  if (Array.isArray(data)) {
    data.forEach((item) => desensitize(item, seen))
    return data
  }
  const fields: Map<string, SensitiveType> | undefined = Reflect.getMetadata(SENSITIVE_FIELDS, data.constructor)
  if (fields) {
    for (const [field, type] of fields) {
      if (data[field] != null) data[field] = maskValue(type, data[field])
    }
  }
  for (const key of Object.keys(data)) {
    const value = data[key]
    if (value && typeof value === 'object') desensitize(value, seen)
  }
  return data
}

@Injectable()
export class SensitiveInterceptor implements NestInterceptor {
  intercept(_context: ExecutionContext, next: CallHandler): Observable<any> {
    return next.handle().pipe(map((data: any) => desensitize(data)))
  }
}

// 出参打码后，编辑提交可能回传打码值(纯 * 串)或留空：此时视为"不修改"，update 应保持原值不覆盖
export const isMaskedOrEmpty = (value?: string): boolean => !value || /^\*+$/.test(value)

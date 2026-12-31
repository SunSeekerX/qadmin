import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { PipeTransform, Injectable, ArgumentMetadata } from '@nestjs/common'

import { AdminKeys } from 'src/modules/sys_redis_keys'
import { UserEnum } from './decorators/user.decorator'

// ========== PaginationPipe ==========

export const MIN_PAGE_SIZE = 1
export const DEFAULT_PAGE_SIZE = 10
export const MAX_PAGE_SIZE = 1000
export const DEFAULT_PAGE_SIZES = [10, 20, 30, 50, 100, 200, 300, 500, 1000] as const

@Injectable()
export class PaginationPipe implements PipeTransform {
  transform(value: any) {
    // 未传 pageSize（如导出全量或下拉全量查询）保持 take=0 不限条数
    if (value.pageSize === undefined || value.pageSize === null || value.pageSize === '') {
      value.skip = 0
      value.take = 0
      return value
    }
    const rawPageNum = Number(value.pageNum)
    const pageNum = Number.isFinite(rawPageNum) && rawPageNum >= 1 ? Math.trunc(rawPageNum) : 1
    const rawPageSize = Number(value.pageSize)
    const pageSize =
      Number.isFinite(rawPageSize) && rawPageSize >= MIN_PAGE_SIZE
        ? Math.min(Math.trunc(rawPageSize), MAX_PAGE_SIZE)
        : DEFAULT_PAGE_SIZE
    value.pageNum = pageNum
    value.pageSize = pageSize
    value.skip = (pageNum - 1) * pageSize
    value.take = pageSize
    return value
  }
}

// ========== UserInfoPipe ==========

@Injectable()
export class UserInfoPipe implements PipeTransform {
  constructor(@InjectRedis() private readonly redis: Redis) {}
  async transform(value: any, metadata: ArgumentMetadata) {
    const { data } = metadata
    if (!data) return value
    if (data === UserEnum.userId) return value
    if (data === UserEnum.userName) return await this.redis.get(AdminKeys.name(value))
    if (data === UserEnum.nickName) return await this.redis.get(AdminKeys.nickName(value))
    if (data === UserEnum.deptId) return await this.redis.get(AdminKeys.deptId(value))
    if (data === UserEnum.deptName) return await this.redis.get(AdminKeys.deptName(value))
  }
}

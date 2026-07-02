import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { PipeTransform, Injectable, ArgumentMetadata } from '@nestjs/common'

import { AdminKeys } from 'src/modules/sys_redis_keys'
import { UserEnum } from './decorators/user.decorator'

// ========== PaginationPipe ==========

@Injectable()
export class PaginationPipe implements PipeTransform {
  transform(value: any) {
    const skip = value.pageNum ? (value.pageNum - 1) * value.pageSize : 0
    const take = value.pageSize ?? 0
    value.skip = skip
    value.take = take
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

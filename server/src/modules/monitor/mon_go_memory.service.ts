import { BadRequestException, ConflictException, Injectable, InternalServerErrorException, Logger } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { InjectRedis } from '@nestjs-modules/ioredis'
import Redis from 'ioredis'
import type { Repository } from 'typeorm'

import { SysConfig } from 'src/modules/system/system.entities'
import { GoMemoryKeys, GoMemoryRedisKeyTTL, SysKeys } from 'src/modules/sys_redis_keys'
import { DistributedLockService } from 'src/shared/distributed_lock.service'
import type { MonGoMemoryConfigDto } from './monitor.dto'

const CONFIG_KEY = 'monitor_go_memory_limit_mib'
const MAX_LIMIT_MIB = Math.floor(Number.MAX_SAFE_INTEGER / 1048576)

export const parseGoMemoryLimit = (raw: string): number => {
  const limit = Number(raw)
  if (!/^\d+$/.test(raw) || !Number.isSafeInteger(limit) || limit > MAX_LIMIT_MIB) {
    throw new BadRequestException('Go 内存软上限配置无效')
  }
  return limit
}

@Injectable()
export class MonGoMemoryService {
  private readonly logger = new Logger(MonGoMemoryService.name)

  constructor(
    @InjectRepository(SysConfig) private readonly configs: Repository<SysConfig>,
    @InjectRedis() private readonly redis: Redis,
    private readonly locks: DistributedLockService,
  ) {}

  async getConfig(): Promise<MonGoMemoryConfigDto> {
    const row = await this.configs.findOneBy({ configKey: CONFIG_KEY })
    return { limitMiB: row ? parseGoMemoryLimit(row.configValue) : 0 }
  }

  async saveConfig(input: MonGoMemoryConfigDto, operator: string): Promise<MonGoMemoryConfigDto> {
    // Nest 持久化同一配置并通知 Go,不将 Go 软上限误套到 Node/V8.
    const saved = await this.locks.withLock(GoMemoryKeys.configLock, async () => {
      const row = await this.configs.findOneBy({ configKey: CONFIG_KEY })
      const now = new Date()
      const configValue = String(input.limitMiB)
      if (row) {
        await this.configs.update({ configId: row.configId }, { configValue, updateTime: now, updateBy: operator })
      } else {
        await this.configs.insert({
          configName: 'Go 内存软上限(MiB)', configKey: CONFIG_KEY, configValue, configType: 'N',
          createTime: now, updateTime: now, createBy: operator, updateBy: operator,
        })
      }
      this.logger.log(`Go 内存软上限已保存 previousMiB=${row?.configValue ?? '0'} limitMiB=${input.limitMiB} operator=${operator}`)
      try {
        await this.redis.del(SysKeys.config(CONFIG_KEY))
        await this.redis.publish(GoMemoryKeys.configUpdatedChannel, JSON.stringify({ entity: 'go_memory_config', action: 'reload' }))
      } catch (error) {
        this.logger.error('Go 内存配置已保存,刷新通知失败', error instanceof Error ? error.stack : String(error))
        throw new InternalServerErrorException('配置已保存,进程刷新通知失败,请查看实际生效值')
      }
      return { limitMiB: input.limitMiB }
    }, GoMemoryRedisKeyTTL.configLock)
    if (!saved) throw new ConflictException('其他管理员正在保存,请稍后重试')
    return saved
  }
}

/*
https://docs.nestjs.com/providers#services
*/
import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { FindOptionsWhere, In, Like, Not, Repository } from 'typeorm'

import { bizDateRangeWhere } from 'src/common/env'
import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import { SysKeys, ConfigSyncKeys } from 'src/modules/sys_redis_keys'
import { ReqAddSysConfigDto, ReqSysConfigListDto } from './system.dto'
import { SysConfig } from './system.entities'

@Injectable()
export class SysConfigService {
  constructor(
    @InjectRepository(SysConfig)
    private readonly sysConfigRepository: Repository<SysConfig>,
    @InjectRedis() private readonly redis: Redis,
  ) {}

  /* 新增或更改 */
  async addOrUpdate(reqAddConfigDto: ReqAddSysConfigDto) {
    const configId = (reqAddConfigDto as SysConfig).configId
    const existing = configId ? await this.findById(configId) : null
    const sysConfig = await this.findByConfigKey(reqAddConfigDto.configKey, configId)
    if (sysConfig) throw new ApiException('参数键值已存在，请更换')
    const __t = new Date(); (reqAddConfigDto as any).configId ? ((reqAddConfigDto as any).updateTime = __t) : ((reqAddConfigDto as any).createTime = (reqAddConfigDto as any).updateTime = __t)
    const saved = await this.sysConfigRepository.save(reqAddConfigDto)
    if (existing && existing.configKey !== reqAddConfigDto.configKey) await this.redis.del(SysKeys.config(existing.configKey))
    await this.redis.del(SysKeys.config(reqAddConfigDto.configKey))
    await this.broadcastConfigChange()
    return saved
  }

  private async broadcastConfigChange() {
    const version = await this.redis.incr(ConfigSyncKeys.version)
    await this.redis.publish(ConfigSyncKeys.refreshChannel, String(version))
  }

  /* 分页查询 */
  async list(reqConfigListDto: ReqSysConfigListDto): Promise<PaginatedDto<SysConfig>> {
    const where: FindOptionsWhere<SysConfig> = {}
    if (reqConfigListDto.configName) {
      where.configName = Like(`%${reqConfigListDto.configName}%`)
    }
    if (reqConfigListDto.configKey) {
      where.configKey = Like(`%${reqConfigListDto.configKey}%`)
    }
    if (reqConfigListDto.configType) {
      where.configType = reqConfigListDto.configType
    }
    if (reqConfigListDto.params) {
      const range = bizDateRangeWhere(reqConfigListDto.params.beginTime, reqConfigListDto.params.endTime)
      if (range) where.createTime = range
    }
    const result = await this.sysConfigRepository.findAndCount({
      where,
      skip: reqConfigListDto.skip,
      take: reqConfigListDto.take,
    })
    return {
      rows: result[0],
      total: result[1],
    }
  }

  /* 通过id查询 */
  async findById(configId: number) {
    return await this.sysConfigRepository.findOneBy({ configId })
  }

  /* 通过id数组删除 */
  async delete(configIdArr: number[] | string[]) {
    const idArr = configIdArr.map(id => Number(id)).filter(id => Number.isFinite(id))
    const items = await this.sysConfigRepository.find({ where: { configId: In(idArr) } })
    const result = await this.sysConfigRepository.delete(idArr)
    const keys = items.map(it => SysKeys.config(it.configKey))
    if (keys.length) await this.redis.del(...keys)
    await this.broadcastConfigChange()
    return result
  }

  /* 通过字参数键名查询 */
  async findByConfigKey(configKey: string, configId?: number) {
    const where: FindOptionsWhere<SysConfig> = { configKey }
    if (configId) {
      where.configId = Not(configId)
    }
    return await this.sysConfigRepository.findOne({ where })
  }

  /* 通过参数键名 懒查询参数值,并缓存进入redis  */
  async lazyFindByConfigKey(configKey: string) {
    let configValue = await this.redis.get(SysKeys.config(configKey))
    if (configValue) {
      return configValue
    } else {
      const sysConfig = await this.sysConfigRepository.findOneBy({ configKey })
      configValue = sysConfig ? sysConfig.configValue : ''
      await this.redis.set(SysKeys.config(configKey), configValue)
      return configValue
    }
  }

  /* 清除缓存数据 */
  async refreshCache() {
    const stream = this.redis.scanStream({ match: SysKeys.configPattern, count: 100 })
    const keysToDelete: string[] = []
    for await (const keys of stream) {
      keysToDelete.push(...keys)
    }
    if (keysToDelete.length) {
      await this.redis.del(...keysToDelete)
    }
  }

  /* 跨模块门面：按键名直读配置值（不写空缓存） */
  async getValueByKey(configKey: string): Promise<string | null> {
    const row = await this.sysConfigRepository.findOneBy({ configKey })
    return row ? row.configValue : null
  }

  /* 跨模块门面：按键名幂等写入系统内部配置，返回写入前旧值 */
  async upsertValueByKey(params: {
    configKey: string
    configValue: string
    configName: string
    configType?: string
    remark?: string
    operator?: string
    clearCache?: boolean
  }): Promise<{ previousValue: string | null; existed: boolean }> {
    const existing = await this.sysConfigRepository.findOneBy({ configKey: params.configKey })
    const now = new Date()
    if (existing) {
      await this.sysConfigRepository.update(
        { configId: existing.configId },
        {
          configValue: params.configValue,
          updateTime: now,
          ...(params.operator !== undefined ? { updateBy: params.operator } : {}),
        },
      )
    } else {
      await this.sysConfigRepository.insert({
        configName: params.configName,
        configKey: params.configKey,
        configValue: params.configValue,
        ...(params.configType !== undefined ? { configType: params.configType } : {}),
        ...(params.remark !== undefined ? { remark: params.remark } : {}),
        createTime: now,
        updateTime: now,
        ...(params.operator !== undefined ? { createBy: params.operator, updateBy: params.operator } : {}),
      })
    }
    if (params.clearCache !== false) {
      await this.redis.del(SysKeys.config(params.configKey))
    }
    return { previousValue: existing?.configValue ?? null, existed: Boolean(existing) }
  }

  /* 跨模块门面：清理单键缓存 */
  async invalidateKeyCache(configKey: string): Promise<void> {
    await this.redis.del(SysKeys.config(configKey))
  }
}

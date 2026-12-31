/*
https://docs.nestjs.com/providers#services
*/

import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { FindOptionsWhere, Like, Not, Repository } from 'typeorm'

import { bizDateRangeWhere } from 'src/common/env'
import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import { SysKeys, SysRedisKeyTTL } from 'src/modules/sys_redis_keys'
import * as dtos from './system.dto'
import { SysDictData, SysDictType } from './system.entities'

// 全量清缓存会删除版本键，重建时使用 Redis 时间，避免旧读再次匹配初始代次。
const dictVersionLua = `local version = redis.call('GET', KEYS[1])
if not version then
  local now = redis.call('TIME')
  version = now[1] .. string.format('%06d', tonumber(now[2]))
  redis.call('SET', KEYS[1], version)
end
if ARGV[1] == 'invalidate' then
  redis.call('INCR', KEYS[1])
  for i = 2, #KEYS do redis.call('DEL', KEYS[i]) end
  return 1
end
return version`
const fillDictLua = `if redis.call('GET', KEYS[1]) ~= ARGV[1] then return 0 end
redis.call('SET', KEYS[2], ARGV[2], 'EX', ARGV[3])
return 1`

@Injectable()
export class DictService {
  constructor(
    @InjectRepository(SysDictType)
    private readonly dictTypeRepository: Repository<SysDictType>,
    @InjectRepository(SysDictData)
    private readonly dictDataRepository: Repository<SysDictData>,
    @InjectRedis() private readonly redis: Redis,
  ) {}
  /* 按受影响字典类型精确失效共享 Redis 缓存（自动去重并忽略空值） */
  private async invalidateDictCache(dictTypes: Array<string | null | undefined>) {
    const keys = Array.from(new Set(dictTypes.filter((item): item is string => Boolean(item)))).map((dictType) => SysKeys.dict(dictType))
    if (keys.length) {
      await this.redis.eval(dictVersionLua, keys.length + 1, SysKeys.dictVersion, ...keys, 'invalidate')
    }
  }

  /* 新增或者编辑字典类型 */
  async addOrUpdateType(dto: dtos.ReqAddSysDictTypeDto) {
    const dictId = (dto as SysDictType).dictId
    if (await this.findByDictType(dto.dictType, dictId)) throw new ApiException('该字典类型已存在，请更换')
    const oldDictType = await this.dictTypeRepository.manager.transaction(async (manager) => {
      const repo = manager.getRepository(SysDictType)
      const existing = dictId ? await repo.findOne({ where: { dictId }, lock: { mode: 'pessimistic_write' } }) : null
      if (dictId && !existing) throw new ApiException('字典类型不存在')
      const previous = existing?.dictType
      const now = new Date()
      await repo.save(Object.assign(new SysDictType(), dto, dictId ? { updateTime: now } : { createTime: now, updateTime: now }))
      return previous
    })
    await this.invalidateDictCache([oldDictType, dto.dictType])
  }

  /* 字典类型list */
  async typeList(reqDictTypeListDto: dtos.ReqSysDictTypeListDto) {
    const where: FindOptionsWhere<SysDictType> = {}
    if (reqDictTypeListDto.dictName) {
      where.dictName = Like(`%${reqDictTypeListDto.dictName}%`)
    }
    if (reqDictTypeListDto.dictType) {
      where.dictType = Like(`%${reqDictTypeListDto.dictType}%`)
    }
    if (reqDictTypeListDto.status) {
      where.status = reqDictTypeListDto.status
    }
    if (reqDictTypeListDto.params) {
      const range = bizDateRangeWhere(reqDictTypeListDto.params.beginTime, reqDictTypeListDto.params.endTime)
      if (range) where.createTime = range
    }
    const result = await this.dictTypeRepository.findAndCount({
      where,
      order: { createTime: 1 },
      skip: reqDictTypeListDto.skip,
      take: reqDictTypeListDto.take,
    })
    return {
      rows: result[0],
      total: result[1],
    }
  }

  /* 通过字典类型查询 */
  async findByDictType(dictType: string, dictId?: number): Promise<SysDictType> {
    const where: FindOptionsWhere<SysDictType> = {
      dictType,
    }
    if (dictId) {
      where.dictId = Not(dictId)
    }
    return this.dictTypeRepository.findOne({
      where,
    })
  }

  /* 通过字典id数组删除 */
  async deleteByDictIdArr(dictIdArr: string[]) {
    if (!dictIdArr?.length) return
    const names = await this.dictTypeRepository.manager.transaction(async (manager) => {
      const types = manager.getRepository(SysDictType)
      const rows = await types.createQueryBuilder('type')
        .where('type.dictId IN (:...ids)', { ids: dictIdArr })
        .orderBy('type.dictId', 'ASC')
        .setLock('pessimistic_write')
        .getMany()
      const used = await manager.getRepository(SysDictData).createQueryBuilder('item')
        .select('DISTINCT item.dictTypeId', 'id')
        .where('item.dictTypeId IN (:...ids)', { ids: dictIdArr })
        .getRawMany<{ id: number }>()
      if (used.length) {
        throw new ApiException(`字典编号为${used.map((item) => item.id).join('、')}的字典存在字典值，请先删除字典值`)
      }
      await types.delete(dictIdArr)
      return rows.map((item) => item.dictType)
    })
    await this.invalidateDictCache(names)
  }

  /* 通过id 查找字典类型 */
  async findDictTypeById(dictId: number) {
    return await this.dictTypeRepository.findOneBy({ dictId })
  }

  /* 通过 dictType 获取 字典数据(排除停用的) 并缓存进入redis（统一 24h TTL，命中不续期）*/
  async getDictDataByDictType(dictType: string): Promise<SysDictData[]> {
    const dictDataArrString = await this.redis.get(SysKeys.dict(dictType))
    if (dictDataArrString) {
      try {
        return JSON.parse(dictDataArrString)
      } catch {
        // 缓存损坏时回查 DB 自愈
      }
    }
    const version = await this.redis.eval(dictVersionLua, 1, SysKeys.dictVersion, 'read') as string
    const dictDataArr = await this.dictDataRepository
      .createQueryBuilder('dictData')
      .innerJoin('sys_dict_type', 'dictType', 'dictType.dict_id = dictData.dict_type_dict_id AND dictType.status = 0 AND dictType.dict_type = :dictType', {
        dictType,
      })
      .where('dictData.status = 0')
      .orderBy('dictData.dictSort')
      .getMany()
    await this.redis.eval(fillDictLua, 2, SysKeys.dictVersion, SysKeys.dict(dictType), version, JSON.stringify(dictDataArr), SysRedisKeyTTL.DICT_CACHE)
    return dictDataArr
  }

  /* 清除缓存 */
  async refreshCache() {
    await this.redis.eval(dictVersionLua, 1, SysKeys.dictVersion, 'invalidate')
    const stream = this.redis.scanStream({ match: SysKeys.dictPattern, count: 100 })
    const keysToDelete: string[] = []
    for await (const keys of stream) {
      keysToDelete.push(...keys)
    }
    if (keysToDelete.length) {
      await this.redis.del(...keysToDelete)
    }
  }

  /* 分页查询字典数据 */
  async dictDataList(reqDictDataListDto: dtos.ReqSysDictDataListDto): Promise<PaginatedDto<SysDictData>> {
    const where: FindOptionsWhere<SysDictData> = {}
    if (reqDictDataListDto.status) {
      where.status = reqDictDataListDto.status
    }
    if (reqDictDataListDto.dictLabel) {
      where.dictLabel = Like(`%${reqDictDataListDto.dictLabel}%`)
    }
    const result = await this.dictDataRepository
      .createQueryBuilder('dictData')
      .innerJoin('sys_dict_type', 'dictType', 'dictType.dict_id = dictData.dict_type_dict_id AND dictType.dict_type = :dictType', {
        dictType: reqDictDataListDto.dictType,
      })
      .where(where)
      .orderBy('dictData.dictSort', 'ASC')
      .addOrderBy('dictData.createTime', 'ASC')
      .skip(reqDictDataListDto.skip)
      .take(reqDictDataListDto.take)
      .getManyAndCount()
    return {
      rows: result[0],
      total: result[1],
    }
  }

  /* 新增或者编辑字典数据 */
  async addOrUpdateDictData(dto: dtos.ReqAddSysDictDataDto) {
    const dictCode = (dto as dtos.ReqUpdateSysDictDataDto).dictCode
    if (await this.getDictDataByTypeOrValue(dto.dictType, dto.dictValue, dictCode)) {
      throw new ApiException('该数据键值已存在，请更换')
    }
    const result = await this.dictDataRepository.manager.transaction(async (manager) => {
      const repo = manager.getRepository(SysDictData)
      const types = manager.getRepository(SysDictType)
      const lock = { mode: 'pessimistic_read' } as const
      // 等待上一笔移动提交后再读实际归属，避免漏清中间字典。
      const existing = dictCode ? await repo.findOne({ where: { dictCode }, lock: { mode: 'pessimistic_write' } }) : null
      if (dictCode && !existing) throw new ApiException('字典数据不存在')
      const previous = existing?.dictTypeId
        ? await types.findOne({ where: { dictId: existing.dictTypeId }, lock })
        : null
      const target = await types.findOne({ where: { dictType: dto.dictType }, lock })
      if (!target) throw new ApiException('字典类型不存在')
      const now = new Date()
      const data = Object.assign(new SysDictData(), dto, { dictTypeId: target.dictId, updateTime: now }) as SysDictData
      if (!dictCode) data.createTime = now
      const saved = await repo.save(data)
      return { saved, previous: previous?.dictType, target: target.dictType }
    })
    await this.invalidateDictCache([result.previous, result.target])
    return result.saved
  }

  /* 通过dictCode获取字典数据 */
  async findDictDataById(dictCode: number) {
    const dictData = await this.dictDataRepository
      .createQueryBuilder('dictData')
      .innerJoinAndMapOne('dictData.dictType', 'sys_dict_type', 'dt', 'dt.dict_id = dictData.dict_type_dict_id')
      .where('dictData.dictCode = :dictCode', { dictCode })
      .getOne()
    const reqUpdateDictDataDto = Object.assign(new dtos.ReqUpdateSysDictDataDto(), dictData) as dtos.ReqUpdateSysDictDataDto
    reqUpdateDictDataDto.dictType = dictData.dictType.dictType
    return reqUpdateDictDataDto
  }

  /* 删除字典数据 */
  async deleteDictDataByids(dictDataArr: number[] | string[]) {
    if (!dictDataArr?.length) return { raw: [], affected: 0 }
    const { affectedRows, result } = await this.dictDataRepository.manager.transaction(async (manager) => {
      const repo = manager.getRepository(SysDictData)
      const affectedRows = await repo.createQueryBuilder('dictData')
        .innerJoin('sys_dict_type', 'dictType', 'dictType.dict_id = dictData.dict_type_dict_id')
        .select('dictType.dict_type', 'dictType')
        .where('dictData.dict_data IN (:...ids)', { ids: dictDataArr })
        .orderBy('dictData.dictCode', 'ASC')
        .setLock('pessimistic_write')
        .getRawMany<{ dictType: string }>()
      return { affectedRows, result: await repo.delete(dictDataArr) }
    })
    await this.invalidateDictCache(affectedRows.map((row) => row.dictType))
    return result
  }

  /* 通过字典类型和数据键值查询数据 */
  async getDictDataByTypeOrValue(dictType: string, dictValue: string, dictCode?: number): Promise<SysDictData> {
    const queryBuilder = this.dictDataRepository
      .createQueryBuilder('dictData')
      .innerJoin('sys_dict_type', 'dictType', 'dictType.dict_id = dictData.dict_type_dict_id AND dictType.dict_type = :dictType', { dictType })
      .where({ dictValue })
    if (dictCode) {
      queryBuilder.andWhere({
        dictCode: Not(dictCode),
      })
    }
    return await queryBuilder.getOne()
  }
}

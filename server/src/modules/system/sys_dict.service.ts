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
import { SysKeys } from 'src/modules/sys_redis_keys'
import * as dtos from './system.dto'
import { SysDictData, SysDictType } from './system.entities'

@Injectable()
export class DictService {
  constructor(
    @InjectRepository(SysDictType)
    private readonly dictTypeRepository: Repository<SysDictType>,
    @InjectRepository(SysDictData)
    private readonly dictDataRepository: Repository<SysDictData>,
    @InjectRedis() private readonly redis: Redis,
  ) {}
  /* 新增或者编辑字典类型 */
  async addOrUpdateType(reqAddDictTypeDto: dtos.ReqAddSysDictTypeDto) {
    const dictType = await this.findByDictType(reqAddDictTypeDto.dictType, (reqAddDictTypeDto as SysDictType).dictId)
    if (dictType) throw new ApiException('该字典类型已存在，请更换')
    const __t = new Date(); (reqAddDictTypeDto as any).dictId ? ((reqAddDictTypeDto as any).updateTime = __t) : ((reqAddDictTypeDto as any).createTime = (reqAddDictTypeDto as any).updateTime = __t)
    await this.dictTypeRepository.save(reqAddDictTypeDto)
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
    const dictTypeList = await this.dictTypeRepository.find({
      where: {
        dictId: In(dictIdArr),
      },
    })
    const errorList = []
    for (const dt of dictTypeList) {
      const count = await this.dictDataRepository.count({ where: { dictTypeId: dt.dictId } })
      if (count > 0) errorList.push(dt)
    }
    if (errorList.length) {
      const idArr = errorList.map((item) => item.dictId)
      throw new ApiException(`字典编号为${idArr.join('、')}的字典存在字典值，请先删除字典值`)
    } else {
      await this.dictTypeRepository.delete(dictIdArr)
    }
  }

  /* 通过id 查找字典类型 */
  async findDictTypeById(dictId: number) {
    return await this.dictTypeRepository.findOneBy({ dictId })
  }

  /* 通过 dictType 获取 字典数据(排除停用的) 并缓存进入redis*/
  async getDictDataByDictType(dictType: string): Promise<SysDictData[]> {
    const dictDataArrString = await this.redis.get(SysKeys.dict(dictType))
    if (dictDataArrString) {
      return JSON.parse(dictDataArrString)
    } else {
      const dictDataArr = await this.dictDataRepository
        .createQueryBuilder('dictData')
        .innerJoin('sys_dict_type', 'dictType', 'dictType.dict_id = dictData.dict_type_dict_id AND dictType.status = 0 AND dictType.dict_type = :dictType', {
          dictType,
        })
        .where('dictData.status = 0')
        .orderBy('dictData.dictSort')
        .getMany()
      await this.redis.set(SysKeys.dict(dictType), JSON.stringify(dictDataArr))
      return dictDataArr
    }
  }

  /* 清除缓存 */
  async refreshCache() {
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
  async addOrUpdateDictData(reqAddDictDataDto: dtos.ReqAddSysDictDataDto) {
    const oneDictData = await this.getDictDataByTypeOrValue(
      reqAddDictDataDto.dictType,
      reqAddDictDataDto.dictValue,
      (reqAddDictDataDto as any).dictCode,
    )
    if (oneDictData) throw new ApiException('该数据键值已存在，请更换')
    const dictType = await this.findByDictType(reqAddDictDataDto.dictType)
    if (!dictType) throw new ApiException('字典类型不存在')
    const dictData = Object.assign(new SysDictData(), reqAddDictDataDto) as SysDictData
    dictData.dictTypeId = dictType.dictId
    const __t = new Date(); (dictData as any).dictCode ? ((dictData as any).updateTime = __t) : ((dictData as any).createTime = (dictData as any).updateTime = __t)
    return this.dictDataRepository.save(dictData)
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
    return await this.dictDataRepository.delete(dictDataArr)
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

import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { FindOptionsWhere, Like, Repository } from 'typeorm'

import { bizDateRangeWhere } from 'src/common/env'
import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import * as dtos from './infra.dto'
import { InfraApiAccessLog, InfraApiErrorLog } from './infra.entities'

@Injectable()
export class ApiLogService {
  constructor(
    @InjectRepository(InfraApiAccessLog) private readonly accessRepository: Repository<InfraApiAccessLog>,
    @InjectRepository(InfraApiErrorLog) private readonly errorRepository: Repository<InfraApiErrorLog>,
  ) {}

  /* 写访问日志（热路径，调用方 fire-and-forget） */
  addAccessLog(log: InfraApiAccessLog) {
    return this.accessRepository.insert(log)
  }

  /* 写错误日志（热路径，调用方 fire-and-forget） */
  addErrorLog(log: InfraApiErrorLog) {
    return this.errorRepository.insert(log)
  }

  async accessList(dto: dtos.ReqInfraApiAccessLogListDto): Promise<PaginatedDto<InfraApiAccessLog>> {
    const where: FindOptionsWhere<InfraApiAccessLog> = {}
    if (dto.requestUrl) where.requestUrl = Like(`%${dto.requestUrl}%`)
    if (dto.userId) where.userId = dto.userId
    if (dto.params) {
      const range = bizDateRangeWhere(dto.params.beginTime, dto.params.endTime)
      if (range) where.createTime = range
    }
    const result = await this.accessRepository.findAndCount({ where, order: { id: 'DESC' }, skip: dto.skip, take: dto.take })
    return { rows: result[0], total: result[1] }
  }

  async errorList(dto: dtos.ReqInfraApiErrorLogListDto): Promise<PaginatedDto<InfraApiErrorLog>> {
    const where: FindOptionsWhere<InfraApiErrorLog> = {}
    if (dto.requestUrl) where.requestUrl = Like(`%${dto.requestUrl}%`)
    if (dto.processStatus) where.processStatus = dto.processStatus
    const result = await this.errorRepository.findAndCount({ where, order: { id: 'DESC' }, skip: dto.skip, take: dto.take })
    return { rows: result[0], total: result[1] }
  }

  /* 更新错误日志处理状态 */
  async updateErrorProcess(id: number, processStatus: string) {
    const exist = await this.errorRepository.findOneBy({ id })
    if (!exist) throw new ApiException('错误日志不存在')
    await this.errorRepository.update({ id }, { processStatus })
  }

  /* 清空访问日志 */
  cleanAccess() {
    return this.accessRepository.createQueryBuilder().delete().execute()
  }

  /* 删除某时间点之前的访问日志，分批 LIMIT 1000 避免长锁，返回删除条数 */
  cleanAccessBefore(cutoff: Date): Promise<number> {
    return this.deleteBefore('api_access_log', cutoff)
  }

  /* 删除某时间点之前的错误日志，分批 LIMIT 1000，返回删除条数 */
  cleanErrorBefore(cutoff: Date): Promise<number> {
    return this.deleteBefore('api_error_log', cutoff)
  }

  // 分批删除过期日志：单批 1000 条，循环到无更多。table 为内部常量表名，非用户输入。
  private async deleteBefore(table: 'api_access_log' | 'api_error_log', cutoff: Date): Promise<number> {
    let total = 0
    for (;;) {
      const result = await this.accessRepository.query(
        `DELETE FROM \`${table}\` WHERE create_time < ? LIMIT 1000`,
        [cutoff],
      )
      const affected = Number(result?.affectedRows ?? 0)
      total += affected
      if (affected < 1000) break
    }
    return total
  }
}

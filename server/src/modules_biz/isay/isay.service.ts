import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { FindOptionsWhere, Like, Repository } from 'typeorm'

import { PaginatedDto } from 'src/common/base_dto'
import * as dtos from './isay.dto'
import { BizIsay } from './isay.entities'

@Injectable()
export class IsayService {
  constructor(
    @InjectRepository(BizIsay)
    private readonly isayRepo: Repository<BizIsay>,
  ) {}

  async add(dto: dtos.ReqAddIsayDto) {
    const now = new Date()
    return await this.isayRepo.insert({ ...dto, createTime: now, updateTime: now })
  }

  async update(dto: dtos.ReqUpdateIsayDto) {
    return await this.isayRepo.update(dto.id, { content: dto.content, status: dto.status, updateBy: dto.updateBy, updateTime: new Date() })
  }

  async list(dto: dtos.ReqIsayListDto): Promise<PaginatedDto<BizIsay>> {
    const where: FindOptionsWhere<BizIsay> = {}
    if (dto.status) where.status = dto.status
    if (dto.keyword) where.content = Like(`%${dto.keyword}%`)
    const result = await this.isayRepo.findAndCount({
      where,
      order: { createTime: 'DESC' },
      skip: dto.skip,
      take: dto.take,
    })
    return { rows: result[0], total: result[1] }
  }

  async publicList(dto: dtos.ReqIsayListDto): Promise<PaginatedDto<Pick<BizIsay, 'id' | 'content' | 'createTime'>>> {
    const where: FindOptionsWhere<BizIsay> = { status: '0' }
    if (dto.keyword) where.content = Like(`%${dto.keyword}%`)
    const result = await this.isayRepo.findAndCount({
      select: { id: true, content: true, createTime: true },
      where,
      order: { createTime: 'DESC' },
      skip: dto.skip,
      take: dto.take,
    })
    return { rows: result[0], total: result[1] }
  }

  async findById(id: number) {
    return this.isayRepo.findOneBy({ id })
  }

  async delete(idArr: number[] | string[]) {
    return this.isayRepo.delete(idArr)
  }
}

/*
https://docs.nestjs.com/providers#services
*/

import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import * as tenantHelper from 'src/common/tenant_repository'
import * as tenantContext from 'src/common/tenant_context'
import { ReqAddSysNoticeDto, ReqSysNoeiceList } from './system.dto'
import { SysNotice } from './system.entities'

@Injectable()
export class NoticeService {
  constructor(
    @InjectRepository(SysNotice)
    private readonly noticeRepository: Repository<SysNotice>,
  ) {}
  private fields({ noticeTitle, noticeType, noticeContent, status, remark, updateBy }: ReqAddSysNoticeDto) {
    return { noticeTitle, noticeType, noticeContent, status, remark, updateBy, updateTime: new Date() }
  }

  async create(notice: ReqAddSysNoticeDto) {
    const fields = this.fields(notice)
    await this.noticeRepository.insert({
      ...fields, tenantId: tenantContext.getRequiredTenantId(), createBy: notice.createBy, createTime: fields.updateTime,
    })
  }

  async update(notice: SysNotice) {
    if (!Number.isSafeInteger(notice.noticeId) || notice.noticeId <= 0) throw new ApiException('公告不存在或不属于当前租户')
    const where = { noticeId: notice.noticeId, tenantId: tenantContext.getRequiredTenantId() }
    const result = await this.noticeRepository.update(where, this.fields(notice))
    if (!result.affected && !(await this.noticeRepository.existsBy(where))) {
      throw new ApiException('公告不存在或不属于当前租户')
    }
  }

  /* 分页查询 */
  async list(reqNoeiceList: ReqSysNoeiceList): Promise<PaginatedDto<SysNotice>> {
    const where: FindOptionsWhere<SysNotice> = { ...tenantHelper.tenantWhere() }
    if (reqNoeiceList.noticeTitle) {
      where.noticeTitle = Like(`%${reqNoeiceList.noticeTitle}%`)
    }
    if (reqNoeiceList.createBy) {
      where.createBy = Like(`%${reqNoeiceList.createBy}%`)
    }
    if (reqNoeiceList.noticeType) {
      where.noticeType = reqNoeiceList.noticeType
    }
    const result = await this.noticeRepository.findAndCount({
      select: { noticeId: true, noticeTitle: true, createBy: true, createTime: true, noticeType: true, status: true },
      where,
      skip: reqNoeiceList.skip,
      take: reqNoeiceList.take,
    })
    return {
      rows: result[0],
      total: result[1],
    }
  }

  /* 通过id查询 */
  async findById(noticeId: number) {
    return this.noticeRepository.findOneBy({ noticeId, ...tenantHelper.tenantWhere() })
  }

  /* 删除（按租户过滤，防跨租户删） */
  async delete(noticeIdArr: number[] | string[]) {
    return this.noticeRepository.delete({
      ...tenantHelper.tenantWhere(),
      noticeId: In(noticeIdArr as Array<number | string>),
    } as FindOptionsWhere<SysNotice>)
  }
}

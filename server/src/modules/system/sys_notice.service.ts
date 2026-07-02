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
  /* 新增或编辑 */
  async addOrUpdate(reqAddNoticeDto: ReqAddSysNoticeDto) {
    const noticeId = (reqAddNoticeDto as any).noticeId
    if (noticeId) {
      const exist = await this.findById(noticeId)
      if (!exist) throw new ApiException('公告不存在或不属于当前租户')
      ;(reqAddNoticeDto as any).tenantId = exist.tenantId
    } else {
      // 明文 dto 非实体实例，Subscriber 拦不到，手动设租户号
      ;(reqAddNoticeDto as any).tenantId = tenantContext.getRequiredTenantId()
    }
    const __t = new Date(); (reqAddNoticeDto as any).noticeId ? ((reqAddNoticeDto as any).updateTime = __t) : ((reqAddNoticeDto as any).createTime = (reqAddNoticeDto as any).updateTime = __t)
    return await this.noticeRepository.save(reqAddNoticeDto)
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

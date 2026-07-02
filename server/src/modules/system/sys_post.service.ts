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
import { ReqAddSysPostDto, ReqSysPostListDto } from './system.dto'
import { SysPost } from './system.entities'

@Injectable()
export class PostService {
  constructor(@InjectRepository(SysPost) private readonly postRepository: Repository<SysPost>) {}

  /* 通过岗位编码查询 */
  async findByPostCode(postCode: string) {
    return await this.postRepository.findOneBy({ postCode, ...tenantHelper.tenantWhere() })
  }

  /* 新增或编辑 */
  async addOrUpdate(reqAddPostDto: ReqAddSysPostDto) {
    const postId = (reqAddPostDto as any).postId
    if (postId) {
      const exist = await this.findById(postId)
      if (!exist) throw new ApiException('岗位不存在或不属于当前租户')
      ;(reqAddPostDto as any).tenantId = exist.tenantId
    } else {
      // 明文 dto 非实体实例，Subscriber 拦不到，手动设租户号
      ;(reqAddPostDto as any).tenantId = tenantContext.getRequiredTenantId()
    }
    const __t = new Date()
    ;(reqAddPostDto as any).postId ? ((reqAddPostDto as any).updateTime = __t) : ((reqAddPostDto as any).createTime = (reqAddPostDto as any).updateTime = __t)
    await this.postRepository.save(reqAddPostDto)
  }

  /* 分页查询 */
  async list(reqPostListDto: ReqSysPostListDto): Promise<PaginatedDto<SysPost>> {
    const where: FindOptionsWhere<SysPost> = { ...tenantHelper.tenantWhere() }
    if (reqPostListDto.postCode) {
      where.postCode = Like(`%${reqPostListDto.postCode}%`)
    }
    if (reqPostListDto.postName) {
      where.postName = Like(`%${reqPostListDto.postName}%`)
    }
    if (reqPostListDto.status) {
      where.status = reqPostListDto.status
    }
    const result = await this.postRepository.findAndCount({
      select: { postId: true, postCode: true, postName: true, createTime: true, postSort: true, status: true, createBy: true, remark: true },
      where,
      order: {
        postSort: 1,
        createTime: 1,
      },
      skip: reqPostListDto.skip,
      take: reqPostListDto.take,
    })
    return {
      rows: result[0],
      total: result[1],
    }
  }

  /* 通过id查找 */
  async findById(postId: number) {
    return await this.postRepository.findOneBy({ postId, ...tenantHelper.tenantWhere() })
  }

  /* 通过id数组删除（按租户过滤，防跨租户删） */
  async delete(postIdArr: number[] | string[]) {
    return await this.postRepository.delete({
      ...tenantHelper.tenantWhere(),
      postId: In(postIdArr as Array<number | string>),
    } as FindOptionsWhere<SysPost>)
  }

  /* 通过 id 数组查询所有符合的数据 */
  async listByIdArr(idArr: number[]) {
    return this.postRepository.find({
      where: {
        ...tenantHelper.tenantWhere(),
        postId: In(idArr),
      },
    })
  }
}

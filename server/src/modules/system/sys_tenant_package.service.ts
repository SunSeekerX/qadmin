import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import * as dtos from './system.dto'
import { SysTenantPackage } from './system.entities'

@Injectable()
export class TenantPackageService {
  constructor(
    @InjectRepository(SysTenantPackage) private readonly packageRepository: Repository<SysTenantPackage>,
  ) {}

  /* 新增套餐 */
  async addPackage(dto: dtos.ReqAddSysPackageDto) {
    await this.validNameDuplicate(dto.name)
    const pkg = Object.assign(new SysTenantPackage(), dto)
    pkg.createTime = pkg.updateTime = new Date()
    await this.packageRepository.save(pkg)
  }

  /* 编辑套餐，菜单变化时级联更新该套餐下所有租户的角色权限 */
  async updatePackage(dto: dtos.ReqUpdateSysPackageDto, onMenuChange?: (packageId: number, menuIds: number[]) => Promise<void>) {
    const old = await this.findById(dto.packageId)
    if (!old) throw new ApiException('套餐不存在')
    await this.validNameDuplicate(dto.name, dto.packageId)
    const menuChanged = JSON.stringify([...old.menuIds].sort()) !== JSON.stringify([...dto.menuIds].sort())
    const pkg = Object.assign(new SysTenantPackage(), dto)
    pkg.updateTime = new Date()
    await this.packageRepository.save(pkg)
    if (menuChanged && onMenuChange) await onMenuChange(dto.packageId, dto.menuIds)
  }

  /* 分页查询套餐 */
  async list(dto: dtos.ReqSysPackageListDto): Promise<PaginatedDto<SysTenantPackage>> {
    const where: FindOptionsWhere<SysTenantPackage> = { delFlag: '0' }
    if (dto.name) where.name = Like(`%${dto.name}%`)
    if (dto.status) where.status = dto.status
    const result = await this.packageRepository.findAndCount({
      where,
      order: { createTime: 1 },
      skip: dto.skip,
      take: dto.take,
    })
    return { rows: result[0], total: result[1] }
  }

  /* 启用套餐列表（新增/编辑租户时下拉用） */
  listEnabled() {
    return this.packageRepository.find({
      select: { packageId: true, name: true },
      where: { delFlag: '0', status: '0' },
      order: { createTime: 1 },
    })
  }

  /* 通过 id 查询 */
  findById(packageId: number) {
    return this.packageRepository.findOneBy({ packageId, delFlag: '0' })
  }

  /* 校验套餐合法（存在/未停用），返回套餐 */
  async validPackage(packageId: number): Promise<SysTenantPackage> {
    const pkg = await this.findById(packageId)
    if (!pkg) throw new ApiException('租户套餐不存在')
    if (pkg.status === '1') throw new ApiException(`套餐【${pkg.name}】已被停用`)
    return pkg
  }

  /* 删除套餐：删除前校验无租户在用，防悬空 package_id */
  async delete(packageIdArr: number[], updateBy: string, countInUse: (packageId: number) => Promise<number>) {
    for (const packageId of packageIdArr) {
      const used = await countInUse(packageId)
      if (used > 0) {
        const pkg = await this.findById(packageId)
        throw new ApiException(`套餐【${pkg ? pkg.name : packageId}】仍被 ${used} 个租户使用，无法删除`)
      }
    }
    return this.packageRepository
      .createQueryBuilder()
      .update()
      .set({ delFlag: '2', updateBy, updateTime: new Date() })
      .where({ packageId: In(packageIdArr) })
      .execute()
  }

  private async validNameDuplicate(name: string, excludeId?: number) {
    const exist = await this.packageRepository.findOne({ where: { name, delFlag: '0' } })
    if (exist && exist.packageId !== excludeId) throw new ApiException('套餐名已存在，请更换')
  }
}

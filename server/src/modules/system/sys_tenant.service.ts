import bcrypt from 'bcryptjs'
import { Injectable } from '@nestjs/common'
import { ModuleRef } from '@nestjs/core'
import { InjectRepository } from '@nestjs/typeorm'
import { DataSource, FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import { bizError } from 'src/common/i18n/error_code'
import { SharedService } from 'src/shared/shared.service'
import * as tenantContext from 'src/common/tenant_context'
import { SysUser, SysRole, SysTenant } from './system.entities'
import { MenuService } from './sys_menu.service'
import { SysConfigService } from './sys_config.service'
import { AuthService } from './sys_auth.service'
import { TenantPackageService } from './sys_tenant_package.service'
import * as dtos from './system.dto'

@Injectable()
export class TenantService {
  constructor(
    @InjectRepository(SysTenant) private readonly tenantRepository: Repository<SysTenant>,
    @InjectRepository(SysUser) private readonly userRepository: Repository<SysUser>,
    @InjectRepository(SysRole) private readonly roleRepository: Repository<SysRole>,
    private readonly menuService: MenuService,
    private readonly packageService: TenantPackageService,
    private readonly sharedService: SharedService,
    private readonly sysConfigService: SysConfigService,
    private readonly moduleRef: ModuleRef,
    private readonly dataSource: DataSource,
  ) {}

  /* 校验租户合法（存在/未停用/未过期），供 Guard、登录复用 */
  async validTenant(tenantId: number) {
    // 系统租户（平台超管）始终合法
    if (tenantId === SysTenant.PACKAGE_ID_SYSTEM) return
    const tenant = await this.tenantRepository.findOneBy({ tenantId, delFlag: '0' })
    if (!tenant) throw bizError('TENANT_NOT_EXIST')
    if (tenant.status === '1') throw bizError('TENANT_DISABLED', { name: tenant.name })
    if (tenant.expireTime && new Date(tenant.expireTime).getTime() < Date.now()) {
      throw bizError('TENANT_EXPIRED', { name: tenant.name })
    }
  }

  /* 启用租户列表（登录页下拉，公开） */
  getSimpleList() {
    return this.tenantRepository.find({
      select: { tenantId: true, name: true },
      where: { delFlag: '0', status: '0' },
      order: { createTime: 1 },
    })
  }

  /* 按绑定域名查启用租户编号（登录页按域名自动定位，公开），等价芋道 getTenantByWebsite */
  async getTenantIdByWebsite(website: string): Promise<number | null> {
    if (!website) return null
    const tenant = await this.tenantRepository.findOne({ select: { tenantId: true }, where: { website, delFlag: '0', status: '0' }, order: { tenantId: 'ASC' } })
    return tenant ? tenant.tenantId : null
  }

  /* 按租户名查启用租户编号（登录页按名取号，公开），等价芋道 getTenantByName */
  async getTenantIdByName(name: string): Promise<number | null> {
    if (!name) return null
    const tenant = await this.tenantRepository.findOne({ select: { tenantId: true }, where: { name, delFlag: '0', status: '0' } })
    return tenant ? tenant.tenantId : null
  }

  /* 全部启用租户编号（定时任务按租户遍历用），等价芋道 getTenantIdList */
  async getTenantIdList(): Promise<number[]> {
    const rows = await this.tenantRepository.find({ select: { tenantId: true }, where: { delFlag: '0', status: '0' } })
    return rows.map((row) => row.tenantId)
  }

  /* 某租户套餐可用菜单编号；系统租户(0)返回 null 表示不受套餐限制，供角色菜单约束与菜单树过滤 */
  async getTenantAllowedMenuIds(tenantId: number): Promise<number[] | null> {
    if (tenantId === 0) return null
    const tenant = await this.tenantRepository.findOneBy({ tenantId, delFlag: '0' })
    if (!tenant) return []
    const pkg = await this.packageService.findById(tenant.packageId)
    return pkg ? pkg.menuIds : []
  }

  /* 租户自助注册：受系统配置开关与默认套餐控制，复用 createTenant 建租户+管理员（公开） */
  async registerTenant(dto: dtos.ReqRegisterSysTenantDto) {
    const enabled = await this.sysConfigService.lazyFindByConfigKey('tenant_register_enabled')
    if (enabled !== 'true' && enabled !== '1' && enabled !== 'Y') throw new ApiException('租户注册未开放')
    // 防滥用：自助注册必须通过图形验证码（uuid+code），配合控制器层 @Throttle 限流
    const authService = this.moduleRef.get(AuthService, { strict: false })
    await authService.checkImgCaptcha(dto.uuid, dto.code)
    const packageIdStr = await this.sysConfigService.lazyFindByConfigKey('tenant_register_package_id')
    const packageId = Number(packageIdStr)
    if (!packageIdStr || !Number.isFinite(packageId) || packageId <= 0) throw new ApiException('租户注册套餐未配置')
    const addDto = Object.assign(new dtos.ReqAddSysTenantDto(), {
      name: dto.name,
      contactName: dto.contactName ?? '',
      contactMobile: dto.contactMobile ?? '',
      website: null,
      status: '0',
      packageId,
      expireTime: null,
      accountCount: 0,
      username: dto.username,
      password: dto.password,
    })
    return this.createTenant(addDto, 'register')
  }

  /* 新增租户：建租户 → 在租户上下文内建管理员角色 + 管理员用户 → 回填 contactUserId */
  async createTenant(dto: dtos.ReqAddSysTenantDto, createBy: string) {
    await this.validNameDuplicate(dto.name)
    await this.validWebsiteDuplicate(dto.website)
    const pkg = await this.packageService.validPackage(dto.packageId)

    // 1. 建租户记录
    const tenant = Object.assign(new SysTenant(), {
      name: dto.name,
      contactName: dto.contactName,
      contactMobile: dto.contactMobile,
      website: dto.website || null,
      status: dto.status ?? '0',
      packageId: dto.packageId,
      expireTime: dto.expireTime,
      accountCount: dto.accountCount,
    })
    tenant.createBy = tenant.updateBy = createBy
    tenant.createTime = tenant.updateTime = new Date()
    let saved: SysTenant
    try {
      saved = await this.tenantRepository.save(tenant)
    } catch (e) {
      // 并发下应用层 validWebsiteDuplicate 漏判时，由 DB 唯一索引(uk_website)兜底，转友好提示
      if (e?.code === 'ER_DUP_ENTRY' || e?.errno === 1062) throw new ApiException('该域名已被其他租户绑定，请更换')
      throw e
    }
    const tenantId = saved.tenantId

    // 2. 在新租户上下文内建管理员角色 + 用户（subscriber 自动填 tenantId）
    await tenantContext.runWithTenant(tenantId, async () => {
      const menus = await this.menuService.listByIdArr(pkg.menuIds)
      const role = Object.assign(new SysRole(), {
        roleName: '租户管理员',
        // 用 tenant_admin 而非 admin：admin 在登录态会被授予 *:*:* 全局旁路，
        // 租户管理员的权限必须由套餐菜单计算，限定在本租户可用范围内
        roleKey: 'tenant_admin',
        roleSort: 0,
        dataScope: '1',
        menuCheckStrictly: true,
        deptCheckStrictly: true,
        status: '0',
        delFlag: '0',
        remark: '系统自动生成',
      })
      role.createBy = role.updateBy = createBy
      role.createTime = role.updateTime = new Date()
      const savedRole = await this.roleRepository.save(role)
      // 角色-菜单关联手工写入关联表
      if (menus.length) {
        await this.dataSource.query(
          `INSERT INTO sys_role_menu (role_id, menu_id) VALUES ${menus.map(() => '(?, ?)').join(',')}`,
          menus.flatMap((m) => [savedRole.roleId, m.menuId]),
        )
      }

      const user = Object.assign(new SysUser(), {
        userName: dto.username,
        nickName: dto.username,
        password: await bcrypt.hash(dto.password, 10),
        salt: '',
        status: '0',
        delFlag: '0',
      })
      user.createBy = user.updateBy = createBy
      user.createTime = user.updateTime = new Date()
      const savedUser = await this.userRepository.save(user)
      // 用户-角色关联手工写入关联表
      await this.dataSource.query('INSERT INTO sys_user_role (user_id, role_id) VALUES (?, ?)', [savedUser.userId, savedRole.roleId])

      // 3. 回填租户管理员用户编号
      await this.tenantRepository.update({ tenantId }, { contactUserId: savedUser.userId, updateTime: new Date() })
    })
    return tenantId
  }

  /* 编辑租户；套餐变化时级联更新该租户角色权限 */
  async updateTenant(dto: dtos.ReqUpdateSysTenantDto, updateBy: string) {
    const old = await this.tenantRepository.findOneBy({ tenantId: dto.tenantId, delFlag: '0' })
    if (!old) throw new ApiException('租户不存在')
    if (old.packageId === SysTenant.PACKAGE_ID_SYSTEM) throw new ApiException('系统租户不允许修改')
    await this.validNameDuplicate(dto.name, dto.tenantId)
    await this.validWebsiteDuplicate(dto.website, dto.tenantId)
    const pkg = await this.packageService.validPackage(dto.packageId)
    try {
      await this.tenantRepository.update(
        { tenantId: dto.tenantId },
        {
          name: dto.name,
          contactName: dto.contactName,
          contactMobile: dto.contactMobile,
          website: dto.website || null,
          status: dto.status,
          packageId: dto.packageId,
          expireTime: dto.expireTime,
          accountCount: dto.accountCount,
          updateBy,
          updateTime: new Date(),
        },
      )
    } catch (e) {
      // 并发下应用层 validWebsiteDuplicate 漏判时，由 DB 唯一索引(uk_website)兜底，转友好提示
      if (e?.code === 'ER_DUP_ENTRY' || e?.errno === 1062) throw new ApiException('该域名已被其他租户绑定，请更换')
      throw e
    }
    if (old.packageId !== dto.packageId) await this.updateTenantRoleMenu(dto.tenantId, pkg.menuIds)
  }

  /* 删除租户（系统租户禁删） */
  async deleteTenant(tenantIdArr: number[], updateBy: string) {
    for (const tenantId of tenantIdArr) {
      const tenant = await this.tenantRepository.findOneBy({ tenantId, delFlag: '0' })
      if (tenant && tenant.packageId === SysTenant.PACKAGE_ID_SYSTEM) throw new ApiException('系统租户不允许删除')
    }
    return this.tenantRepository
      .createQueryBuilder()
      .update()
      .set({ delFlag: '2', updateBy, updateTime: new Date() })
      .where({ tenantId: In(tenantIdArr) })
      .execute()
  }

  /* 套餐菜单变更时级联更新某租户的角色权限：管理员角色替换为套餐菜单，其他角色取交集 */
  async updateTenantRoleMenu(tenantId: number, menuIds: number[]) {
    await tenantContext.runWithTenant(tenantId, async () => {
      const validMenuIds = (await this.menuService.listByIdArr(menuIds)).map((m) => m.menuId)
      const allowedSet = new Set(validMenuIds)
      const roles = await this.roleRepository.find({ where: { tenantId, delFlag: '0' } })
      for (const role of roles) {
        let newMenuIds: number[]
        if (role.roleKey === 'tenant_admin') {
          // 管理员角色：替换为套餐全部菜单
          newMenuIds = validMenuIds
        } else {
          // 其他角色：与套餐菜单取交集（移除超出套餐的菜单）
          const rows: { menu_id: number }[] = await this.dataSource.query('SELECT menu_id FROM sys_role_menu WHERE role_id = ?', [role.roleId])
          newMenuIds = rows.map((r) => r.menu_id).filter((id) => allowedSet.has(id))
        }
        await this.dataSource.query('DELETE FROM sys_role_menu WHERE role_id = ?', [role.roleId])
        if (newMenuIds.length) {
          await this.dataSource.query(
            `INSERT INTO sys_role_menu (role_id, menu_id) VALUES ${newMenuIds.map(() => '(?, ?)').join(',')}`,
            newMenuIds.flatMap((mid) => [role.roleId, mid]),
          )
        }
        await this.roleRepository.update({ roleId: role.roleId }, { updateTime: new Date() })
      }
    })
  }

  /* 套餐菜单变更入口，供 package service 级联调用：更新所有用该套餐的租户 */
  async onPackageMenuChange(packageId: number, menuIds: number[]) {
    const tenants = await this.tenantRepository.find({ where: { packageId, delFlag: '0' } })
    for (const tenant of tenants) await this.updateTenantRoleMenu(tenant.tenantId, menuIds)
  }

  /* 统计仍在使用某套餐的租户数（删除套餐前校验，防悬空 package_id） */
  countByPackageId(packageId: number) {
    return this.tenantRepository.count({ where: { packageId, delFlag: '0' } })
  }

  /* 分页查询租户 */
  async list(dto: dtos.ReqSysTenantListDto): Promise<PaginatedDto<SysTenant>> {
    const where: FindOptionsWhere<SysTenant> = { delFlag: '0' }
    if (dto.name) where.name = Like(`%${dto.name}%`)
    if (dto.status) where.status = dto.status
    const result = await this.tenantRepository.findAndCount({
      where,
      order: { createTime: 1 },
      skip: dto.skip,
      take: dto.take,
    })
    return { rows: result[0], total: result[1] }
  }

  /* 通过 id 查询 */
  findById(tenantId: number) {
    return this.tenantRepository.findOneBy({ tenantId, delFlag: '0' })
  }

  private async validNameDuplicate(name: string, excludeId?: number) {
    const exist = await this.tenantRepository.findOne({ where: { name, delFlag: '0' } })
    if (exist && exist.tenantId !== excludeId) throw new ApiException('租户名已存在，请更换')
  }

  // 校验绑定域名唯一（空域名不参与，允许多租户不绑定）；防止域名定位路由到任意租户
  private async validWebsiteDuplicate(website?: string, excludeId?: number) {
    if (!website) return
    const exist = await this.tenantRepository.findOne({ where: { website, delFlag: '0' } })
    if (exist && exist.tenantId !== excludeId) throw new ApiException('该域名已被其他租户绑定，请更换')
  }
}

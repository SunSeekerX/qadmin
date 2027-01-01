import bcrypt from 'bcryptjs'
import { Injectable } from '@nestjs/common'
import { ModuleRef } from '@nestjs/core'
import { InjectRepository } from '@nestjs/typeorm'
import { DataSource, FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { PaginatedDto } from 'src/common/base_dto'
import { env } from 'src/common/env'
import { DateTime } from 'src/common/libs'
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

const DATE_ONLY_RE = /^\d{4}-\d{2}-\d{2}$/
const NAIVE_DATETIME_RE = /^\d{4}-\d{2}-\d{2}[ T]\d{2}:\d{2}:\d{2}$/
const RFC3339_RE = /^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:\.\d+)?(?:Z|[+-]\d{2}:\d{2})$/i

/* 解析租户过期时间：未传(set=false) / 显式 null 或空串(set=true,value=null) / 纯日期按业务时区 23:59:59 转 UTC / 带时区转 UTC / 无时区按业务时区转 UTC / 非法格式抛 400 */
export function parseTenantExpireTime(input: unknown): { set: boolean; value: Date | null } {
  if (input === undefined) return { set: false, value: null }
  if (input === null) return { set: true, value: null }
  if (input instanceof Date) {
    if (Number.isNaN(input.getTime())) throw new ApiException('过期时间格式不正确', 400, 'VALIDATION_FAILED')
    return { set: true, value: new Date(Math.floor(input.getTime() / 1000) * 1000) }
  }
  if (typeof input !== 'string') throw new ApiException('过期时间格式不正确', 400, 'VALIDATION_FAILED')
  const raw = input.trim()
  if (raw === '') return { set: true, value: null }
  if (DATE_ONLY_RE.test(raw)) {
    const dt = DateTime.fromFormat(raw, 'yyyy-MM-dd', { zone: env.bizTimezone })
    if (!dt.isValid) throw new ApiException('过期时间格式不正确', 400, 'VALIDATION_FAILED')
    return { set: true, value: dt.set({ hour: 23, minute: 59, second: 59, millisecond: 0 }).toUTC().toJSDate() }
  }
  if (RFC3339_RE.test(raw)) {
    const dt = DateTime.fromISO(raw, { setZone: true })
    if (!dt.isValid) throw new ApiException('过期时间格式不正确', 400, 'VALIDATION_FAILED')
    return { set: true, value: dt.set({ millisecond: 0 }).toUTC().toJSDate() }
  }
  if (NAIVE_DATETIME_RE.test(raw)) {
    const fmt = raw.includes('T') ? "yyyy-MM-dd'T'HH:mm:ss" : 'yyyy-MM-dd HH:mm:ss'
    const dt = DateTime.fromFormat(raw, fmt, { zone: env.bizTimezone })
    if (!dt.isValid) throw new ApiException('过期时间格式不正确', 400, 'VALIDATION_FAILED')
    return { set: true, value: dt.toUTC().toJSDate() }
  }
  throw new ApiException('过期时间格式不正确', 400, 'VALIDATION_FAILED')
}

const TENANT_REMARK_MAX_CHARS = 255

export function appendDeletedWebsiteRemark(remark: string | null | undefined, website: string | null | undefined): string {
  const domain = (website ?? '').trim()
  const base = (remark ?? '').trim()
  if (!domain) return remark ?? ''
  const note = `[已删释放域名:${domain}]`
  if (!base) return [...note].slice(0, TENANT_REMARK_MAX_CHARS).join('')
  const combined = `${base} ${note}`
  if ([...combined].length <= TENANT_REMARK_MAX_CHARS) return combined
  const noteChars = [...note]
  const maxPrefix = TENANT_REMARK_MAX_CHARS - noteChars.length - 1
  if (maxPrefix <= 0) return noteChars.slice(0, TENANT_REMARK_MAX_CHARS).join('')
  return `${[...base].slice(0, maxPrefix).join('')} ${note}`
}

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

  /* 新增租户：同一事务内建租户 → 建管理员角色 + 管理员用户 → 回填 contactUserId */
  async createTenant(dto: dtos.ReqAddSysTenantDto, createBy: string) {
    if (!dto.name || [...dto.name].length > 30) throw new ApiException('租户名长度应为1-30', 400, 'VALIDATION_FAILED')
    if (!dto.username || [...dto.username].length > 30) throw new ApiException('管理员账号长度应为1-30', 400, 'VALIDATION_FAILED')
    if (!dto.password) throw new ApiException('管理员密码不能为空', 400, 'VALIDATION_FAILED')
    const parsedExpire = parseTenantExpireTime(dto.expireTime)
    await this.validNameDuplicate(dto.name)
    await this.validWebsiteDuplicate(dto.website)
    const pkg = await this.packageService.validPackage(dto.packageId)
    const menus = await this.menuService.listByIdArr(pkg.menuIds)
    const hashedPassword = await bcrypt.hash(dto.password, 10)

    try {
      return await this.dataSource.transaction(async (manager) => {
        const now = new Date()
        // 1. 建租户记录
        const tenant = Object.assign(new SysTenant(), {
          name: dto.name,
          contactName: dto.contactName,
          contactMobile: dto.contactMobile,
          website: dto.website || null,
          status: dto.status ?? '0',
          packageId: dto.packageId,
          expireTime: parsedExpire.value,
          accountCount: dto.accountCount,
        })
        tenant.createBy = tenant.updateBy = createBy
        tenant.createTime = tenant.updateTime = now
        const saved = await manager.save(SysTenant, tenant)
        const tenantId = saved.tenantId

        // 2. 在同一事务与新租户上下文内建管理员角色 + 用户 + 关联 + 回填 contactUserId
        await tenantContext.runWithTenant(tenantId, async () => {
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
            tenantId,
          })
          role.createBy = role.updateBy = createBy
          role.createTime = role.updateTime = now
          const savedRole = await manager.save(SysRole, role)
          if (menus.length) {
            await manager.query(
              `INSERT INTO sys_role_menu (role_id, menu_id) VALUES ${menus.map(() => '(?, ?)').join(',')}`,
              menus.flatMap((m) => [savedRole.roleId, m.menuId]),
            )
          }

          const user = Object.assign(new SysUser(), {
            userName: dto.username,
            nickName: dto.username,
            password: hashedPassword,
            salt: '',
            status: '0',
            delFlag: '0',
            tenantId,
          })
          user.createBy = user.updateBy = createBy
          user.createTime = user.updateTime = now
          const savedUser = await manager.save(SysUser, user)
          await manager.query('INSERT INTO sys_user_role (user_id, role_id) VALUES (?, ?)', [savedUser.userId, savedRole.roleId])

          // 3. 回填租户管理员用户编号
          await manager.update(SysTenant, { tenantId }, { contactUserId: savedUser.userId, updateTime: new Date() })
        })
        return tenantId
      })
    } catch (e) {
      // 并发下应用层 validWebsiteDuplicate 漏判时，由 DB 唯一索引(uk_website)兜底，转友好提示
      if (e?.code === 'ER_DUP_ENTRY' || e?.errno === 1062) throw new ApiException('该域名已被其他租户绑定，请更换')
      throw e
    }
  }

  /* 编辑租户；套餐变化时级联更新该租户角色权限 */
  async updateTenant(dto: dtos.ReqUpdateSysTenantDto, updateBy: string) {
    const old = await this.tenantRepository.findOneBy({ tenantId: dto.tenantId, delFlag: '0' })
    if (!old) throw new ApiException('租户不存在')
    if (old.packageId === SysTenant.PACKAGE_ID_SYSTEM) throw new ApiException('系统租户不允许修改')
    const parsedExpire = parseTenantExpireTime(dto.expireTime)
    await this.validNameDuplicate(dto.name, dto.tenantId)
    await this.validWebsiteDuplicate(dto.website, dto.tenantId)
    const pkg = await this.packageService.validPackage(dto.packageId)
    const updateFields: Partial<SysTenant> = {
      name: dto.name,
      contactName: dto.contactName,
      contactMobile: dto.contactMobile,
      website: dto.website || null,
      status: dto.status,
      packageId: dto.packageId,
      accountCount: dto.accountCount,
      updateBy,
      updateTime: new Date(),
    }
    if (parsedExpire.set) updateFields.expireTime = parsedExpire.value
    try {
      await this.tenantRepository.update({ tenantId: dto.tenantId }, updateFields)
    } catch (e) {
      // 并发下应用层 validWebsiteDuplicate 漏判时，由 DB 唯一索引(uk_website)兜底，转友好提示
      if (e?.code === 'ER_DUP_ENTRY' || e?.errno === 1062) throw new ApiException('该域名已被其他租户绑定，请更换')
      throw e
    }
    if (old.packageId !== dto.packageId) await this.updateTenantRoleMenu(dto.tenantId, pkg.menuIds)
  }

  /* 删除租户（系统租户禁删；软删时释放 website 并在 remark 归档历史域名） */
  async deleteTenant(tenantIdArr: number[], updateBy: string) {
    if (!tenantIdArr.length) return
    const now = new Date()
    return this.dataSource.transaction(async (manager) => {
      const repo = manager.getRepository(SysTenant)
      const tenants = await repo.find({ where: { tenantId: In(tenantIdArr) } })
      for (const tenant of tenants) {
        if (tenant.packageId === SysTenant.PACKAGE_ID_SYSTEM) throw new ApiException('系统租户不允许删除')
      }
      for (const tenant of tenants) {
        const releasedWebsite = tenant.website?.trim()
        if (tenant.delFlag === '2' && !releasedWebsite) continue
        const patch: Partial<SysTenant> = {
          delFlag: '2',
          website: null,
          updateBy,
          updateTime: now,
        }
        if (releasedWebsite) {
          patch.remark = appendDeletedWebsiteRemark(tenant.remark, releasedWebsite)
        }
        await repo.update({ tenantId: tenant.tenantId }, patch)
      }
    })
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

  // 校验绑定域名唯一（空域名不参与，允许多租户不绑定）；与 DB 唯一索引 uk_website 保持一致
  private async validWebsiteDuplicate(website?: string, excludeId?: number) {
    if (!website) return
    const exist = await this.tenantRepository.findOne({ where: { website } })
    if (exist && exist.tenantId !== excludeId) throw new ApiException('该域名已被其他租户绑定，请更换')
  }
}

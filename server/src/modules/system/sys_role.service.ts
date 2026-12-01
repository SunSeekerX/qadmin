/*
https://docs.nestjs.com/providers#services
*/

import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { DataSource, FindOptionsWhere, In, Like, Not, Repository } from 'typeorm'

import { bizDateRangeWhere } from 'src/common/env'
import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import { clearUserSessionCacheBatch } from 'src/modules/sys_redis_keys'
import * as tenantHelper from 'src/common/tenant_repository'
import * as tenantContext from 'src/common/tenant_context'
import { DeptService } from './sys_dept.service'
import { MenuService } from './sys_menu.service'
import { ReqSysUserListDto } from './system.dto'
import { UserService } from './sys_user.service'
import { TenantService } from './sys_tenant.service'
import * as dtos from './system.dto'
import { SysRole, SysUser } from './system.entities'

@Injectable()
export class RoleService {
  constructor(
    @InjectRepository(SysRole) private readonly roleRepository: Repository<SysRole>,
    @InjectRepository(SysUser) private readonly userRepository: Repository<SysUser>,
    private readonly menuService: MenuService,
    private readonly deptService: DeptService,
    private readonly userService: UserService,
    private readonly tenantService: TenantService,
    @InjectRedis() private readonly redis: Redis,
    private readonly dataSource: DataSource,
  ) {}

  /* 新增或者编辑 */
  async addOrUpdate(reqAddRoleDto: dtos.ReqAddSysRoleDto | dtos.ReqUpdateSysRoleDto) {
    if (reqAddRoleDto.menuIds != null) await this.assertMenusInTenantPackage(reqAddRoleDto.menuIds)
    const menuArr = reqAddRoleDto.menuIds == null ? null : await this.menuService.listByIdArr(reqAddRoleDto.menuIds)
    const roleId = (reqAddRoleDto as dtos.ReqUpdateSysRoleDto).roleId
    if (roleId) {
      // 编辑：校验角色属于当前租户
      const exist = await this.findById(roleId)
      if (!exist) throw new ApiException('角色不存在或不属于当前租户')
      this.assertNotSuperAdminRole(exist)
      // 校验 roleKey 在当前租户内唯一（排除自身、仅比对未删除行），防把当前角色改成与他人相同的权限字符
      if (reqAddRoleDto.roleKey) {
        const dup = await this.roleRepository.findOneBy({ roleKey: reqAddRoleDto.roleKey, delFlag: '0', roleId: Not(roleId), ...tenantHelper.tenantWhere() })
        if (dup) throw new ApiException('角色权限字符已存在，请更换')
      }
      ;(reqAddRoleDto as any).tenantId = exist.tenantId
    } else {
      // 新增：校验 roleKey 在当前租户内唯一（仅比对未删除行，防重复权限字符导致权限判定歧义），再手动设租户号
      const dup = await this.roleRepository.findOneBy({ roleKey: reqAddRoleDto.roleKey, delFlag: '0', ...tenantHelper.tenantWhere() })
      if (dup) throw new ApiException('角色权限字符已存在，请更换')
      // 明文 dto 非实体实例，Subscriber 拦不到，手动设租户号
      ;(reqAddRoleDto as any).tenantId = tenantContext.getRequiredTenantId()
    }
    const __t = new Date(); (reqAddRoleDto as any).roleId ? ((reqAddRoleDto as any).updateTime = __t) : ((reqAddRoleDto as any).createTime = (reqAddRoleDto as any).updateTime = __t)
    await this.dataSource.transaction(async (manager) => {
      const result = await manager.save(SysRole, reqAddRoleDto as any)
      if (menuArr !== null) {
        await manager.query('DELETE FROM sys_role_menu WHERE role_id = ?', [result.roleId])
        if (menuArr.length) {
          await manager.query(
            `INSERT INTO sys_role_menu (role_id, menu_id) VALUES ${menuArr.map(() => '(?, ?)').join(',')}`,
            menuArr.flatMap((m) => [result.roleId, m.menuId]),
          )
        }
      }
    })
    // 编辑角色(菜单/名称等变更)后失效该角色下用户的登录态，使新权限立即生效；新增角色无关联用户
    if (roleId) await clearUserSessionCacheBatch(this.redis, await this.findUserIdsByRoleIds([roleId]))
  }

  /* 分页查询 */
  async list(reqRoleListDto: dtos.ReqSysRoleListDto): Promise<PaginatedDto<SysRole>> {
    const where: FindOptionsWhere<SysRole> = {
      ...tenantHelper.tenantWhere(),
      delFlag: '0',
    }
    if (reqRoleListDto.roleName) {
      where.roleName = Like(`%${reqRoleListDto.roleName}%`)
    }
    if (reqRoleListDto.roleKey) {
      where.roleKey = Like(`%${reqRoleListDto.roleKey}%`)
    }
    if (reqRoleListDto.status) {
      where.status = reqRoleListDto.status
    }
    if (reqRoleListDto.params) {
      const range = bizDateRangeWhere(reqRoleListDto.params.beginTime, reqRoleListDto.params.endTime)
      if (range) where.createTime = range
    }
    const result = await this.roleRepository.findAndCount({
      select: { roleId: true, roleName: true, roleKey: true, createTime: true, status: true, roleSort: true, createBy: true, remark: true },
      where,
      order: {
        roleSort: 1,
        createTime: 1,
      },
      skip: reqRoleListDto.skip,
      take: reqRoleListDto.take,
    })
    return {
      rows: result[0],
      total: result[1],
    }
  }

  /* 通过id查询 */
  async findById(roleId: number) {
    return this.roleRepository.findOneBy({ roleId, ...tenantHelper.tenantWhere() })
  }

  /* 通过id数组删除 */
  async delete(roleIdArr: string[], userName: string) {
    const targetRoles = await this.listByIdArr(roleIdArr.map(Number))
    for (const role of targetRoles) this.assertNotSuperAdminRole(role)
    const affectedUserIds = await this.findUserIdsByRoleIds(roleIdArr.map(Number))
    const qb = this.roleRepository
      .createQueryBuilder()
      .update()
      .set({ delFlag: '2', updateBy: userName, updateTime: new Date() })
      .where('roleId in (:...roleIdArr) ', { roleIdArr })
    tenantHelper.applyTenantToUpdate(qb)
    const result = await qb.execute()
    await clearUserSessionCacheBatch(this.redis, affectedUserIds)
    return result
  }

  /* 更新数据权限 */
  async updateDataScope(reqDataScopeDto: dtos.ReqSysDataScopeDto) {
    // 校验角色属于当前租户
    const exist = await this.findById(reqDataScopeDto.roleId)
    if (!exist) throw new ApiException('角色不存在或不属于当前租户')
    this.assertNotSuperAdminRole(exist)
    // 先校验传入的所有部门都属于当前租户（listByIdArr 已按租户过滤），含外租户部门则拒绝
    const deptIds = reqDataScopeDto.deptIds || []
    if (deptIds.length) {
      const owned = await this.deptService.listByIdArr(deptIds)
      if (owned.length !== deptIds.length) throw new ApiException('存在不属于当前租户的部门，操作被拒绝')
    }
    let deptArr = []
    if (reqDataScopeDto.deptCheckStrictly) {
      //如果菜单选择父子联动就需要排除 所有父级
      deptArr = await this.deptService.listByIdArrFilter(reqDataScopeDto.deptIds)
    } else {
      deptArr = await this.deptService.listByIdArr(reqDataScopeDto.deptIds)
    }
    ;(reqDataScopeDto as any).tenantId = exist.tenantId
    ;(reqDataScopeDto as any).updateTime = new Date()
    let result: SysRole
    await this.dataSource.transaction(async (manager) => {
      result = await manager.save(SysRole, reqDataScopeDto as any)
      await manager.query('DELETE FROM sys_role_dept WHERE role_id = ?', [reqDataScopeDto.roleId])
      if (deptArr.length) {
        await manager.query(
          `INSERT INTO sys_role_dept (role_id, dept_id) VALUES ${deptArr.map(() => '(?, ?)').join(',')}`,
          deptArr.flatMap((d) => [reqDataScopeDto.roleId, d.deptId]),
        )
      }
    })
    await clearUserSessionCacheBatch(this.redis, await this.findUserIdsByRoleIds([reqDataScopeDto.roleId]))
    return result
  }

  /* 通过id数组查询 */
  listByIdArr(idArr: number[]) {
    return this.roleRepository.find({
      where: {
        ...tenantHelper.tenantWhere(),
        delFlag: '0',
        roleId: In(idArr),
      },
    })
  }

  /* 更改角色状态 */
  async changeStatus(roleId: number, status: string, updateBy: string) {
    const exist = await this.findById(roleId)
    if (!exist) throw new ApiException('角色不存在或不属于当前租户')
    this.assertNotSuperAdminRole(exist)
    const qb = this.roleRepository
      .createQueryBuilder()
      .update()
      .set({ status, updateBy, updateTime: new Date() })
      .where({ roleId })
    tenantHelper.applyTenantToUpdate(qb)
    const result = await qb.execute()
    await clearUserSessionCacheBatch(this.redis, await this.findUserIdsByRoleIds([roleId]))
    return result
  }

  /* 通过角色id 分页 查询该角色下的用户列表 或 不存在的用户 */
  async allocatedListByRoleId(reqAllocatedListDto: dtos.ReqSysAllocatedListDto, reverse?: boolean) {
    let getUserDto = new ReqSysUserListDto()
    getUserDto = Object.assign(getUserDto, reqAllocatedListDto)
    return this.userService.list(getUserDto, reqAllocatedListDto.roleId, reverse)
  }

  /* 取消角色下的用户 */
  async cancel(roleId: number, userIdArr: number[] | string[]) {
    await this.assertRoleAndUsersSameTenant(roleId, userIdArr)
    await this.assertNotSuperAdminRoleId(roleId)
    if (userIdArr.length) {
      await this.dataSource.query(
        `DELETE FROM sys_user_role WHERE role_id = ? AND user_id IN (${userIdArr.map(() => '?').join(',')})`,
        [roleId, ...userIdArr],
      )
    }
    await clearUserSessionCacheBatch(this.redis, (userIdArr as Array<number | string>).map(Number))
  }

  /* 给角色添加用户 */
  async selectAll(roleId: number, userIdArr: number[] | string[]) {
    await this.assertRoleAndUsersSameTenant(roleId, userIdArr)
    await this.assertNotSuperAdminRoleId(roleId)
    const numericIds = (userIdArr as Array<number | string>).map(Number)
    if (numericIds.length) {
      await this.dataSource.query(
        `INSERT INTO sys_user_role (user_id, role_id) VALUES ${numericIds.map(() => '(?, ?)').join(',')}`,
        numericIds.flatMap((uid) => [uid, roleId]),
      )
    }
    await clearUserSessionCacheBatch(this.redis, numericIds)
  }

  /* 查这些角色下的所有用户 id（角色/数据权限变更后失效其登录态用） */
  private async findUserIdsByRoleIds(roleIdArr: number[]): Promise<number[]> {
    if (!roleIdArr.length) return []
    const rows = await this.userRepository
      .createQueryBuilder('user')
      .select('DISTINCT user.userId', 'userId')
      .innerJoin('sys_user_role', 'ur', 'ur.user_id = user.user_id AND ur.role_id IN (:...roleIdArr)', { roleIdArr })
      .getRawMany()
    return rows.map((row) => Number(row.userId))
  }

  /* 超管角色成员不允许经授权接口(selectAll/cancel)增删，防绕过角色锚点保护(#21/#24) */
  private async assertNotSuperAdminRoleId(roleId: number) {
    const role = await tenantContext.runIgnore(() =>
      this.roleRepository.findOne({ select: { roleId: true, roleKey: true }, where: { roleId } }),
    )
    if (role) this.assertNotSuperAdminRole(role)
  }

  /* 超级管理员角色(role_key='admin')是权限锚点(getInfo 特判为 *:*:*)，禁止修改/删除 */
  private assertNotSuperAdminRole(role: SysRole) {
    if (role && (role.roleKey === 'admin' || role.roleId === 1)) {
      throw new ApiException('超级管理员角色受保护，不允许修改或删除')
    }
  }

  /* 同租户校验：角色与待绑定用户必须都属于当前租户（裸 relation().add/remove 无 SELECT 可依赖，显式校验） */
  private async assertRoleAndUsersSameTenant(roleId: number, userIdArr: number[] | string[]) {
    if (tenantContext.isIgnore()) return
    const tenantId = tenantContext.getTenantId()
    if (tenantId === undefined) return
    // 故意跨租户探测角色归属：忽略过滤读出后再显式比对，保留友好报错并避开 afterLoad 安全网
    const role = await tenantContext.runIgnore(() => this.roleRepository.findOneBy({ roleId }))
    if (!role || role.tenantId !== tenantId) throw new ApiException('角色不存在或不属于当前租户')
    const ids = (userIdArr as Array<number | string>).map((id) => Number(id))
    if (!ids.length) return
    const count = await this.userRepository.count({ where: { userId: In(ids), tenantId } })
    if (count !== ids.length) throw new ApiException('存在不属于当前租户的用户，操作被拒绝')
  }

  /* 非系统租户建/改角色时，所选菜单必须是本租户套餐菜单子集，防越套餐提权 */
  private async assertMenusInTenantPackage(menuIds: number[]) {
    if (tenantContext.isIgnore() || !tenantContext.isEnabled()) return
    const tenantId = tenantContext.getTenantId()
    if (tenantId === undefined || tenantId === 0) return
    const allowed = await this.tenantService.getTenantAllowedMenuIds(tenantId)
    if (allowed === null) return
    const allowedSet = new Set(allowed)
    const invalid = (menuIds || []).filter((id) => !allowedSet.has(id))
    if (invalid.length) throw new ApiException('所选菜单超出当前租户套餐范围')
  }
}

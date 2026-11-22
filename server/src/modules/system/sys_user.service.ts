import bcrypt from 'bcryptjs'
import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { DataSource, FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { bizDateRangeWhere } from 'src/common/env'
import { AdminKeys, clearUserSessionCache } from 'src/modules/sys_redis_keys'
import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import { bizError } from 'src/common/i18n/error_code'
import { SharedService } from 'src/shared/shared.service'
import * as tenantHelper from 'src/common/tenant_repository'
import * as tenantContext from 'src/common/tenant_context'
import { DeptService } from './sys_dept.service'
import { PostService } from './sys_post.service'
import { SysRole, SysTenant, SysUser } from './system.entities'
import * as dtos from './system.dto'
import { ResSysAuthRoleDto, ResSysHasRoleDto } from './system.dto'

// 超级管理员账号固定 user_id=1，受保护：禁止停用/改角色/重置密码/删除
const SUPER_ADMIN_USER_ID = 1

@Injectable()
export class UserService {
  constructor(
    @InjectRepository(SysUser) private readonly userRepository: Repository<SysUser>,
    @InjectRepository(SysRole) private readonly roleRepository: Repository<SysRole>,
    @InjectRepository(SysTenant) private readonly tenantRepository: Repository<SysTenant>,
    private readonly postService: PostService,
    private readonly deptService: DeptService,
    private readonly sharedService: SharedService,
    @InjectRedis() private readonly redis: Redis,
    private readonly dataSource: DataSource,
  ) {}

  /* 通过用户名获取用户,排除停用和删除的,用于登录 */
  async findOneByUsername(username: string) {
    const qb = this.userRepository
      .createQueryBuilder('user')
      .select('user.userId')
      .addSelect('user.userName')
      .addSelect('user.password')
      .addSelect('user.salt')
      .addSelect('user.deptId')
      .leftJoinAndMapOne('user.dept', 'sys_dept', 'dept', 'dept.dept_id = user.dept_dept_id')
      .where({
        userName: username,
        delFlag: '0',
        status: '0',
      })
    tenantHelper.applyTenant(qb, 'user')
    return await qb.getOne()
  }

  /* 通过用户名获取用户,排除删除的 */
  async findOneByUserNameState(username: string) {
    return await this.userRepository.findOne({
      select: { userId: true, userName: true, password: true, salt: true, status: true, delFlag: true },
      where: {
        ...tenantHelper.tenantWhere(),
        userName: username,
        delFlag: '0',
      },
    })
  }

  /* 分页查询用户列表 */
  async list(
    reqUserListDto: dtos.ReqSysUserListDto,
    roleId?: number,
    reverse?: boolean,
    sataScopeSql?: string,
  ): Promise<PaginatedDto<SysUser>> {
    const where: FindOptionsWhere<SysUser> = { delFlag: '0' }
    if (reqUserListDto.userName) {
      where.userName = Like(`%${reqUserListDto.userName}%`)
    }
    if (reqUserListDto.phonenumber) {
      where.phonenumber = Like(`%${reqUserListDto.phonenumber}%`)
    }
    if (reqUserListDto.status) {
      where.status = reqUserListDto.status
    }
    if (reqUserListDto.params) {
      const range = bizDateRangeWhere(reqUserListDto.params.beginTime, reqUserListDto.params.endTime)
      if (range) where.createTime = range
    }
    const deptId = reqUserListDto.deptId ?? ''
    const queryBuilde = this.userRepository
      .createQueryBuilder('user')
    tenantHelper.applyTenant(queryBuilde, 'user')
    if (deptId) {
      queryBuilde.innerJoinAndMapOne('user.dept', 'sys_dept', 'dept', "dept.dept_id = user.dept_dept_id AND concat('.',dept.mpath) like :v", { v: '%.' + deptId + '.%' })
    } else {
      queryBuilde.leftJoinAndMapOne('user.dept', 'sys_dept', 'dept', 'dept.dept_id = user.dept_dept_id')
    }
    if (roleId && !reverse) {
      queryBuilde
        .innerJoin('sys_user_role', 'ur', 'ur.user_id = user.user_id')
        .innerJoin('sys_role', 'role', 'role.role_id = ur.role_id AND role.role_id = :roleId AND role.del_flag = 0', { roleId })
    }
    if (roleId && reverse) {
      queryBuilde.andWhere((qb) => {
        const subQuery = qb
          .subQuery()
          .select('u2.user_id')
          .from('sys_user', 'u2')
          .leftJoin('sys_user_role', 'ur2', 'ur2.user_id = u2.user_id')
          .leftJoin('sys_role', 'role2', 'role2.role_id = ur2.role_id')
          .where('role2.role_id = :roleId', { roleId })
          .getQuery()
        return 'user.userId not in ' + subQuery
      })
    }
    if (sataScopeSql) {
      queryBuilde.andWhere(sataScopeSql)
    }
    const result = await queryBuilde
      .andWhere(where)
      .orderBy('user.createTime', 'ASC')
      .skip(reqUserListDto.skip)
      .take(reqUserListDto.take)
      .getManyAndCount()
    return {
      rows: result[0],
      total: result[1],
    }
  }

  //通过id 查找用户的所有信息
  async userAllInfo(userId: number, dataScopeSql?: string): Promise<SysUser> {
    const qb = this.userRepository
      .createQueryBuilder('user')
      .leftJoinAndMapOne('user.dept', 'sys_dept', 'dept', 'dept.dept_id = user.dept_dept_id AND dept.del_flag = 0')
      .leftJoin('sys_user_post', 'up', 'up.user_id = user.user_id')
      .leftJoinAndMapMany('user.posts', 'sys_post', 'post', 'post.post_id = up.post_id')
      .leftJoin('sys_user_role', 'ur', 'ur.user_id = user.user_id')
      .leftJoinAndMapMany('user.roles', 'sys_role', 'role', 'role.role_id = ur.role_id AND role.del_flag = 0')
      .where('user.userId = :userId', { userId })
      .andWhere('user.delFlag = :delFlag', { delFlag: '0' })
    tenantHelper.applyTenant(qb, 'user')
    if (dataScopeSql) qb.andWhere(dataScopeSql)
    const user = await qb.getOne()
    if (!user) throw bizError('NOT_FOUND')
    return user
  }

  /* 通过id 查询用户的所有信息，排除停用和删除的 */
  async findOneUserAllById(userId: number): Promise<SysUser> {
    const qb = this.userRepository
      .createQueryBuilder('user')
      .leftJoinAndMapOne('user.dept', 'sys_dept', 'dept', 'dept.dept_id = user.dept_dept_id AND dept.del_flag = 0 AND dept.status = 0')
      .leftJoin('sys_user_post', 'up', 'up.user_id = user.user_id')
      .leftJoinAndMapMany('user.posts', 'sys_post', 'post', 'post.post_id = up.post_id AND dept.status = 0')
      .leftJoin('sys_user_role', 'ur', 'ur.user_id = user.user_id')
      .leftJoinAndMapMany('user.roles', 'sys_role', 'role', 'role.role_id = ur.role_id AND role.del_flag = 0 AND role.status = 0')
      .where({
        userId,
        delFlag: '0',
        status: '0',
      })
    tenantHelper.applyTenant(qb, 'user')
    return await qb.getOne()
  }

  /* 新增用户 */
  async addUser(reqAddUserDto: dtos.ReqAddSysUserDto) {
    await this.assertNoSuperAdminRole(reqAddUserDto.roleIds)
    const dept = await this.resolveDept(reqAddUserDto.deptId)
    const posts = await this.resolvePosts(reqAddUserDto.postIds)
    const roles = await this.resolveRoles(reqAddUserDto.roleIds)
    ;(reqAddUserDto as any).deptId = dept ? dept.deptId : null
    if (reqAddUserDto.password) {
      reqAddUserDto.password = await bcrypt.hash(reqAddUserDto.password, 10)
      reqAddUserDto.salt = ''
    }
    // 明文 dto 非实体实例，Subscriber 拦不到，手动设租户号
    const tenantId = tenantContext.getRequiredTenantId()
    await this.validAccountCount(tenantId, 1)
    ;(reqAddUserDto as any).tenantId = tenantId
    ;(reqAddUserDto as any).createTime = (reqAddUserDto as any).updateTime = new Date()
    await this.dataSource.transaction(async (manager) => {
      const result = await manager.save(SysUser, reqAddUserDto as any)
      const userId = result.userId
      if (posts.length) {
        await manager.query(
          `INSERT INTO sys_user_post (user_id, post_id) VALUES ${posts.map(() => '(?, ?)').join(',')}`,
          posts.flatMap((p) => [userId, p.postId]),
        )
      }
      if (roles.length) {
        await manager.query(
          `INSERT INTO sys_user_role (user_id, role_id) VALUES ${roles.map(() => '(?, ?)').join(',')}`,
          roles.flatMap((r) => [userId, r.roleId]),
        )
      }
    })
  }

  /* 编辑用户 */
  async updateUser(reqUpdateUserDto: dtos.ReqUpdateSysUserDto) {
    // 超管账号(user_id=1)不经用户管理编辑(防剥离其 admin 角色锚点；前端已隐藏，本人资料走 profile 接口)
    this.assertNotSuperAdminUser(reqUpdateUserDto.userId)
    // 校验被编辑用户属于当前租户，防跨租户改
    const exist = await this.findById(reqUpdateUserDto.userId)
    if (!exist) throw new ApiException('用户不存在或不属于当前租户')
    // 用户名排重：改成已被他人占用的用户名则拒绝（findOneByUserNameState 按租户+未删除过滤，排除自身）
    if (reqUpdateUserDto.userName) {
      const sameName = await this.findOneByUserNameState(reqUpdateUserDto.userName)
      if (sameName && Number(sameName.userId) !== Number(reqUpdateUserDto.userId)) {
        throw new ApiException('该用户名已存在，请更换')
      }
    }
    await this.assertNoSuperAdminRole(reqUpdateUserDto.roleIds)
    const dept = await this.resolveDept(reqUpdateUserDto.deptId)
    const posts = await this.resolvePosts(reqUpdateUserDto.postIds)
    const roles = await this.resolveRoles(reqUpdateUserDto.roleIds)
    ;(reqUpdateUserDto as any).deptId = dept ? dept.deptId : null
    ;(reqUpdateUserDto as any).tenantId = exist.tenantId
    ;(reqUpdateUserDto as any).updateTime = new Date()
    const userId = reqUpdateUserDto.userId
    await this.dataSource.transaction(async (manager) => {
      await manager.save(SysUser, reqUpdateUserDto as any)
      await manager.query('DELETE FROM sys_user_post WHERE user_id = ?', [userId])
      await manager.query('DELETE FROM sys_user_role WHERE user_id = ?', [userId])
      if (posts.length) {
        await manager.query(
          `INSERT INTO sys_user_post (user_id, post_id) VALUES ${posts.map(() => '(?, ?)').join(',')}`,
          posts.flatMap((p) => [userId, p.postId]),
        )
      }
      if (roles.length) {
        await manager.query(
          `INSERT INTO sys_user_role (user_id, role_id) VALUES ${roles.map(() => '(?, ?)').join(',')}`,
          roles.flatMap((r) => [userId, r.roleId]),
        )
      }
    })
    if (await this.redis.get(AdminKeys.version(reqUpdateUserDto.userId))) {
      await this.redis.set(AdminKeys.version(reqUpdateUserDto.userId), 2) //调整密码版本，强制用户重新登录
    }
  }

  /* 解析部门：传了 deptId 就必须属于本租户（findById 已按租户过滤），否则拒绝 */
  private async resolveDept(deptId?: number) {
    if (!deptId) return undefined
    const dept = await this.deptService.findById(deptId)
    if (!dept) throw new ApiException('部门不存在或不属于当前租户')
    return dept
  }

  /* 解析岗位：返回数量必须与入参一致，否则说明含外租户岗位，拒绝 */
  private async resolvePosts(postIds: number[]) {
    if (!postIds || !postIds.length) return []
    const posts = await this.postService.listByIdArr(postIds)
    if (posts.length !== postIds.length) throw new ApiException('存在不属于当前租户的岗位，操作被拒绝')
    return posts
  }

  /* 解析角色：返回数量必须与入参一致，否则说明含外租户角色，拒绝 */
  private async resolveRoles(roleIds: number[]) {
    if (!roleIds || !roleIds.length) return []
    const roles = await this.listRolesByIds(roleIds)
    if (roles.length !== roleIds.length) throw new ApiException('存在不属于当前租户的角色，操作被拒绝')
    return roles
  }

  /* 校验当前租户账号数未超套餐上限（account_count=0 不限；系统租户/多租户关闭不限），等价芋道 validCount */
  private async validAccountCount(tenantId: number, addCount: number) {
    if (!tenantContext.isEnabled() || tenantId === 0) return
    const tenant = await this.tenantRepository.findOneBy({ tenantId, delFlag: '0' })
    if (!tenant || !tenant.accountCount || tenant.accountCount <= 0) return
    const current = await this.userRepository.count({ where: { tenantId, delFlag: '0' } })
    if (current + addCount > tenant.accountCount) {
      throw new ApiException(`当前租户账号数已达上限（${tenant.accountCount}），无法新增`)
    }
  }

  /* 删除用户 */
  async delete(userIdArr: string[], userName: string) {
    if (userIdArr.map(Number).includes(SUPER_ADMIN_USER_ID)) throw new ApiException('超级管理员账号不允许删除')
    const qb = this.userRepository
      .createQueryBuilder()
      .update()
      .set({
        updateBy: userName,
        delFlag: '2',
        updateTime: new Date(),
      })
      .where({
        userId: In(userIdArr),
        ...tenantHelper.tenantWhere(),
      })
    return await qb.execute()
  }

  /* id查询用户 */
  async findById(userId: number) {
    return await this.userRepository.findOneBy({ userId, ...tenantHelper.tenantWhere() })
  }

  /* 超级管理员账号(user_id=1)受保护，禁止停用/改角色/重置密码/删除 */
  private assertNotSuperAdminUser(userId: number) {
    if (Number(userId) === SUPER_ADMIN_USER_ID) throw new ApiException('超级管理员账号受保护，不允许该操作')
  }

  /* 禁止经管理接口把超级管理员角色(role_key='admin')授予账号，防绕过角色锚点保护(#21/#24) */
  private async assertNoSuperAdminRole(roleIdArr?: number[]) {
    if (!roleIdArr || !roleIdArr.length) return
    const adminRole = await tenantContext.runIgnore(() =>
      this.roleRepository.findOne({ select: { roleId: true }, where: { roleId: In(roleIdArr), roleKey: 'admin' } }),
    )
    if (adminRole) throw new ApiException('超级管理员角色不允许通过该接口分配')
  }

  /* 查询用户鉴权行（真实租户号 + 状态，不受当前上下文影响）；用于 JWT 校验时重新绑定租户并校验用户状态 */
  async findAuthRow(userId: number): Promise<{ tenantId: number; status: string; delFlag: string } | undefined> {
    // 鉴权回源：要读出用户真实租户（可能与请求头租户不同），显式忽略租户过滤，避免被 afterLoad 越界安全网误杀
    const row = await tenantContext.runIgnore(() =>
      this.userRepository.findOne({ select: { userId: true, tenantId: true, status: true, delFlag: true }, where: { userId } }),
    )
    if (!row) return undefined
    return { tenantId: row.tenantId, status: row.status, delFlag: row.delFlag }
  }

  /* 通过id数组查询角色（直查角色表，与 RoleService.listByIdArr 口径一致，避免注入 RoleService 形成循环依赖） */
  listRolesByIds(roleIdArr: number[]) {
    return this.roleRepository.find({ where: { ...tenantHelper.tenantWhere(), delFlag: '0', roleId: In(roleIdArr) } })
  }

  /* 查询全部角色列表（与 RoleService.list 无筛选时口径一致） */
  listAllRoles() {
    return this.roleRepository.find({
      select: { roleId: true, roleName: true, roleKey: true, createTime: true, status: true, roleSort: true, createBy: true, remark: true },
      where: { ...tenantHelper.tenantWhere(), delFlag: '0' },
      order: { roleSort: 1, createTime: 1 },
    })
  }

  /* 更改密码 */
  async resetPwd(userId: number, password: string, updateBy: string) {
    this.assertNotSuperAdminUser(userId)
    const user = await this.findById(userId)
    if (!user) throw new ApiException('用户不存在或不属于当前租户')
    user.updateBy = updateBy
    user.password = await bcrypt.hash(password, 10)
    user.salt = ''
    user.updateTime = new Date()
    await this.userRepository.save(user)
    await clearUserSessionCache(this.redis, userId)
  }

  /* 查询用户被分配的角色和角色列表 */
  async authRole(userId: number): Promise<ResSysAuthRoleDto> {
    const rows = await this.listAllRoles()
    const user = await this.userAllInfo(userId)
    const roles: ResSysHasRoleDto[] = rows.map((item) => {
      if (user.roles.find((role) => role.roleId === item.roleId)) {
        ;(item as ResSysHasRoleDto).flag = true
      } else {
        ;(item as ResSysHasRoleDto).flag = false
      }
      return item as ResSysHasRoleDto
    })
    roles.forEach((item) => {
      if (user.roles.find((role) => role.roleId === item.roleId)) {
        ;(item as any).flag = true
      }
    })
    return {
      roles,
      user,
    }
  }

  /* 给用户分配角色 */
  async updateAuthRole(userId: number, roleIdArr: number[], updateBy: string) {
    this.assertNotSuperAdminUser(userId)
    await this.assertNoSuperAdminRole(roleIdArr)
    const user = await this.findById(userId)
    if (!user) throw new ApiException('用户不存在或不属于当前租户')
    // 角色数量必须与入参一致，含外租户角色则拒绝（不静默丢弃）
    const roles = await this.resolveRoles(roleIdArr)
    user.updateBy = updateBy
    user.updateTime = new Date()
    let result: SysUser
    await this.dataSource.transaction(async (manager) => {
      result = await manager.save(SysUser, user)
      await manager.query('DELETE FROM sys_user_role WHERE user_id = ?', [userId])
      if (roles.length) {
        await manager.query(
          `INSERT INTO sys_user_role (user_id, role_id) VALUES ${roles.map(() => '(?, ?)').join(',')}`,
          roles.flatMap((r) => [userId, r.roleId]),
        )
      }
    })
    // 用户角色变更后失效其登录态，使新权限立即生效（不再随旧会话 TTL 继续放行）
    await clearUserSessionCache(this.redis, userId)
    return result
  }

  /* 改变用户状态 */
  async changeStatus(userId: number, status: string, updateBy: string) {
    this.assertNotSuperAdminUser(userId)
    return await this.userRepository
      .createQueryBuilder()
      .update()
      .set({ status, updateBy, updateTime: new Date() })
      .where({ userId, ...tenantHelper.tenantWhere() })
      .execute()
  }

  /* 更新自己的用户信息 */
  async updataProfile(reqUpdataSelfDto: dtos.ReqSysUpdataSelfDto, userId: number) {
    return await this.userRepository
      .createQueryBuilder()
      .update()
      .set({ ...reqUpdataSelfDto, updateTime: new Date() })
      .where({ userId })
      .execute()
  }

  /* 更新自己的密码 */
  async updateSelfPwd(reqUpdateSelfPwd: dtos.ReqSysUpdateSelfPwd, userId: number) {
    const user = await tenantContext.runIgnore(() => this.userRepository.findOne({
      select: { userId: true, password: true },
      where: { userId, delFlag: '0' },
    }))
    if (!user) throw bizError('NOT_FOUND')
    if (!(await bcrypt.compare(reqUpdateSelfPwd.oldPassword, user.password))) throw new ApiException('旧密码错误')
    await this.userRepository.update({ userId }, {
      password: await bcrypt.hash(reqUpdateSelfPwd.newPassword, 10), salt: '', updateTime: new Date(),
    })
    await clearUserSessionCache(this.redis, userId)
  }

  /* 导入批量插入用户 */
  async insert(data: any, userName: string) {
    const tenantId = tenantContext.getRequiredTenantId()
    await this.validAccountCount(tenantId, Array.isArray(data) ? data.length : 0)
    const userArr: SysUser[] = []
    for await (const iterator of data) {
      let user = new SysUser()
      if (!iterator.userName || !iterator.password || !iterator.nickName)
        throw new ApiException('用户账号、用户昵称、用户密码不能为空')
      const one = await this.findOneByUsername(iterator.userName)
      if (one) throw new ApiException('用户账号已存在，请检查')
      iterator.password = await bcrypt.hash(iterator.password, 10)
      iterator.salt = ''
      iterator.createBy = iterator.updateBy = userName
      // 多租户下不再硬编码 deptId=1（新租户无此部门）。导入行带了 deptId 就用其本租户部门，否则不挂部门
      const dept = await this.resolveDept(iterator.deptId ? Number(iterator.deptId) : undefined)
      if (dept) iterator.deptId = dept.deptId
      // 导入行若自带 roleIds/postIds，按单条新增同口径校验归属：含外租户 ID 直接拒绝（不静默丢弃）；批量插入不写关联表，与原行为一致
      if (iterator.roleIds && iterator.roleIds.length) {
        await this.assertNoSuperAdminRole(iterator.roleIds)
        await this.resolveRoles(iterator.roleIds)
      }
      if (iterator.postIds && iterator.postIds.length) await this.resolvePosts(iterator.postIds)
      user = Object.assign(user, iterator)
      // QueryBuilder.insert() 是 Subscriber 盲区，逐行显式设租户号
      user.tenantId = tenantId
      user.createTime = user.updateTime = new Date()
      userArr.push(user)
    }
    await this.userRepository.createQueryBuilder().insert().into(SysUser).values(userArr).execute()
  }
}

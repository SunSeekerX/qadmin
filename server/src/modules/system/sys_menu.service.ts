/*
https://docs.nestjs.com/providers#services
*/

import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { DataSource, FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { TreeDataDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import { SharedService } from 'src/shared/shared.service'
import * as tenantContext from 'src/common/tenant_context'
import { clearUserSessionCacheBatch } from 'src/modules/sys_redis_keys'
import { ReqAddSysMenuDto, ReqSysMenuListDto, ReqUpdateSysMenu, SysRouter } from './system.dto'
import { SysMenu, SysTenant, SysTenantPackage } from './system.entities'

export interface MenuPermNode {
  menuId: number
  parentId: number | null
  status: string
  perms: string | null
}

// 过滤有效权限：排除自身停用或任一祖先停用的菜单（对齐 Rust auth_cache.rs / Go auth_service.go）
export function filterEnabledMenuPermissions(menus: MenuPermNode[]): string[] {
  const menuMap = new Map<number, MenuPermNode>()
  for (const m of menus) {
    menuMap.set(m.menuId, m)
  }
  const hasDisabledAncestor = (menu: MenuPermNode): boolean => {
    let curParent = menu.parentId
    const visited = new Set<number>([menu.menuId])
    while (curParent !== null && curParent !== 0) {
      if (visited.has(curParent)) break
      visited.add(curParent)
      const parent = menuMap.get(curParent)
      if (!parent) break
      if (parent.status !== '0') return true
      curParent = parent.parentId
    }
    return false
  }
  const seen = new Set<string>()
  const result: string[] = []
  for (const m of menus) {
    if (m.status !== '0' || hasDisabledAncestor(m)) continue
    if (!m.perms) continue
    if (!seen.has(m.perms)) {
      seen.add(m.perms)
      result.push(m.perms)
    }
  }
  return result
}

@Injectable()
export class MenuService {
  constructor(
    @InjectRepository(SysMenu) private readonly menuRepository: Repository<SysMenu>,
    @InjectRepository(SysTenant) private readonly tenantRepository: Repository<SysTenant>,
    @InjectRepository(SysTenantPackage) private readonly tenantPackageRepository: Repository<SysTenantPackage>,
    private readonly sharedService: SharedService,
    private readonly dataSource: DataSource,
    @InjectRedis() private readonly redis: Redis,
  ) {}

  /* 查持有该菜单的角色下所有用户 id（菜单 perms/状态变更后失效其登录态用） */
  private async findUserIdsByMenuId(menuId: number): Promise<number[]> {
    // 含子树：菜单本身 + 所有后代（父菜单 status/层级变化影响后代可见性，对齐 Go/Rust 子树失效）
    const rows: { user_id: number }[] = await this.dataSource.query(
      `SELECT DISTINCT ur.user_id FROM sys_menu m
       JOIN sys_role_menu rm ON rm.menu_id = m.menu_id
       JOIN sys_user_role ur ON ur.role_id = rm.role_id
       WHERE m.menu_id = ? OR concat('.', m.mpath) LIKE ?`,
      [menuId, `%.${menuId}.%`],
    )
    return rows.map((row) => Number(row.user_id))
  }

  /* 新增或编辑菜单 */
  async addOrUpdate(reqAddMenuDto: ReqAddSysMenuDto) {
    let parentMpath = ''
    if (reqAddMenuDto.parentId) {
      const parentMenu = await this.findById(reqAddMenuDto.parentId)
      if (!parentMenu) throw new ApiException('父菜单不存在')
      parentMpath = parentMenu.mpath
    }
    ;(reqAddMenuDto as any).parentMenuId = reqAddMenuDto.parentId || null

    const menuId = (reqAddMenuDto as ReqUpdateSysMenu).menuId
    const isUpdate = !!menuId
    let oldMpath: string | undefined
    if (isUpdate) {
      const existing = await this.findById(menuId)
      oldMpath = existing?.mpath
      // 禁止挂到自己或自己的子孙下面
      if (reqAddMenuDto.parentId && ('.' + parentMpath).includes('.' + menuId + '.')) {
        throw new ApiException('不能将菜单挂载到自身或其子菜单下')
      }
    }
    const __t = new Date()
    ;(reqAddMenuDto as ReqUpdateSysMenu).menuId ? ((reqAddMenuDto as any).updateTime = __t) : ((reqAddMenuDto as any).createTime = (reqAddMenuDto as any).updateTime = __t)
    await this.dataSource.transaction(async (manager) => {
      const saved = await manager.save(SysMenu, reqAddMenuDto as any)
      const newMpath = parentMpath + saved.menuId + '.'
      if (saved.mpath !== newMpath) {
        await manager.update(SysMenu, saved.menuId, { mpath: newMpath })
      }
      // 改父级时同步刷新所有子孙的 mpath 精确前缀（禁止 REPLACE 全局子串替换，防 1.21. 被误改为 9.1.29.1.）
      if (isUpdate && oldMpath && oldMpath !== newMpath) {
        await manager.query(
          'UPDATE sys_menu SET mpath = CONCAT(?, SUBSTRING(mpath, CHAR_LENGTH(?) + 1)) WHERE mpath LIKE ? AND menu_id != ?',
          [newMpath, oldMpath, oldMpath + '%', saved.menuId],
        )
      }
    })
    // 编辑菜单(perms/状态等)影响已分配该菜单的角色，失效相关用户登录态；新增菜单无关联角色，自然空集
    if (isUpdate) await clearUserSessionCacheBatch(this.redis, await this.findUserIdsByMenuId(menuId))
  }

  /* 查询菜单列表 */
  async list(reqMenuListDto: ReqSysMenuListDto) {
    const where: FindOptionsWhere<SysMenu> = {}
    if (reqMenuListDto.menuName) {
      where.menuName = Like(`%${reqMenuListDto.menuName}%`)
    }
    if (reqMenuListDto.status) {
      where.status = reqMenuListDto.status
    }
    return await this.menuRepository
      .createQueryBuilder('menu')
      .select('menu.menuId', 'menuId')
      .addSelect('menu.createTime', 'createTime')
      .addSelect('menu.menuName', 'menuName')
      .addSelect('menu.orderNum', 'orderNum')
      .addSelect('menu.status', 'status')
      .addSelect('menu.perms', 'perms')
      .addSelect('menu.icon', 'icon')
      .addSelect('menu.component', 'component')
      .addSelect('menu.menuType', 'menuType')
      .addSelect('ifnull(menu.parentMenuId,0)', 'parentId')
      .where(where)
      .orderBy('menu.orderNum', 'ASC')
      .addOrderBy('menu.createTime', 'ASC')
      .getRawMany()
  }

  /* 通过id查询 */
  async findById(menuId: number) {
    return this.menuRepository.findOneBy({ menuId })
  }

  /* 通过id查询，返回原始数据 */
  async findRawById(menuId: number | string) {
    return await this.menuRepository
      .createQueryBuilder('menu')
      .select('menu.menuId', 'menuId')
      .addSelect('menu.createTime', 'createTime')
      .addSelect('menu.menuName', 'menuName')
      .addSelect('menu.orderNum', 'orderNum')
      .addSelect('menu.status', 'status')
      .addSelect('menu.perms', 'perms')
      .addSelect('menu.icon', 'icon')
      .addSelect('menu.component', 'component')
      .addSelect('menu.menuType', 'menuType')
      .addSelect('menu.isFrame', 'isFrame')
      .addSelect('menu.isCache', 'isCache')
      .addSelect('menu.visible', 'visible')
      .addSelect('menu.path', 'path')
      .addSelect('menu.query', 'query')
      .addSelect('ifnull(menu.parentMenuId,0)', 'parentId')
      .andWhere('menu.menuId = :menuId', { menuId })
      .getRawOne()
  }

  /* 查询除自己(包括子类) 外的所有 */
  async outList(menuId: number | string) {
    return this.menuRepository
      .createQueryBuilder('menu')
      .select('menu.menuId', 'menuId')
      .addSelect('menu.createTime', 'createTime')
      .addSelect('menu.menuName', 'menuName')
      .addSelect('menu.orderNum', 'orderNum')
      .addSelect('menu.status', 'status')
      .addSelect('menu.perms', 'perms')
      .addSelect('menu.icon', 'icon')
      .addSelect('menu.component', 'component')
      .addSelect('menu.menuType', 'menuType')
      .addSelect('ifnull(menu.parentMenuId,0)', 'parentId')
      .andWhere("concat('.',menu.mpath) not like :v", {
        v: '%.' + menuId + '.%',
      })
      .getRawMany()
  }

  /* 通过 parentId 查询其所有孩子 */
  async findChildsByParentId(parentId: number): Promise<SysMenu[]> {
    return this.menuRepository.createQueryBuilder('menu').where('menu.parentMenuId = :parentId', { parentId }).getMany()
  }

  /* 删除菜单 */
  async delete(menuId: number) {
    const menu = await this.menuRepository.findOneBy({ menuId })
    if (!menu) return
    // 解绑角色关联前先取受影响用户，删除后失效其登录态
    const affectedUserIds = await this.findUserIdsByMenuId(menuId)
    // 解绑该菜单的角色关联（关联表手工删除）
    await this.dataSource.query('DELETE FROM sys_role_menu WHERE menu_id = ?', [menuId])
    const result = await this.menuRepository.delete(menuId)
    await clearUserSessionCacheBatch(this.redis, affectedUserIds)
    return result
  }

  /* 通过Id数组查询 */
  async listByIdArr(menuIdArr: number[]) {
    return this.menuRepository.find({
      where: {
        menuId: In(menuIdArr),
      },
    })
  }

  /* 查询菜单树结构 */
  async treeselect(): Promise<TreeDataDto[]> {
    const menuArr = await this.menuRepository
      .createQueryBuilder('menu')
      .select('menu.menuId', 'id')
      .addSelect('menu.menuName', 'label')
      .addSelect('menu.parentMenuId', 'parentId')
      .orderBy('menu.orderNum', 'ASC')
      .getRawMany()
    const tree = this.sharedService.handleTree(menuArr)
    // 租户管理员只见套餐内菜单（保留含套餐菜单的祖先节点）；系统租户/关闭多租户不裁剪
    const allowed = await this.currentTenantAllowedMenuIds()
    return allowed ? this.pruneTree(tree, new Set(allowed)) : tree
  }

  /* 当前租户套餐可用菜单编号；系统租户(0)/忽略/关闭返回 null=不限 */
  /* 与 TenantService 同逻辑：MenuModule 不能反向依赖 TenantModule（会与其对 MenuModule 的依赖成环），故就近读仓储 */
  private async currentTenantAllowedMenuIds(): Promise<number[] | null> {
    if (tenantContext.isIgnore() || !tenantContext.isEnabled()) return null
    const tenantId = tenantContext.getTenantId()
    if (tenantId === undefined || tenantId === 0) return null
    const tenant = await this.tenantRepository.findOneBy({ tenantId, delFlag: '0' })
    if (!tenant) return []
    const pkg = await this.tenantPackageRepository.findOneBy({ packageId: tenant.packageId, delFlag: '0' })
    return pkg ? pkg.menuIds : []
  }

  /* 按允许集裁剪菜单树：节点自身在集合内或有保留子节点则保留 */
  private pruneTree(nodes: TreeDataDto[], allowed: Set<number>): TreeDataDto[] {
    const result: TreeDataDto[] = []
    for (const node of nodes) {
      const children = node.children ? this.pruneTree(node.children, allowed) : []
      if (allowed.has(node.id) || children.length) result.push({ ...node, children })
    }
    return result
  }

  /* 获取角色的菜单权限列表 */
  async getCheckedKeys(roleId: number): Promise<number[]> {
    let menuArr = await this.menuRepository
      .createQueryBuilder('menu')
      .select('menu.menuId', 'menuId')
      .addSelect('menu.mpath', 'mpath')
      .addSelect('role.menu_check_strictly', 'menuCheckStrictly')
      .innerJoin('sys_role_menu', 'rm', 'rm.menu_id = menu.menu_id')
      .innerJoin('sys_role', 'role', 'role.role_id = rm.role_id')
      .where('rm.role_id = :roleId AND role.del_flag = 0', { roleId })
      .getRawMany()
    // 父子联动标记直接取自上面 join 的角色行，不再依赖 RoleService（消除循环依赖）
    const menuCheckStrictly = menuArr[0]?.menuCheckStrictly
    if (menuCheckStrictly) {
      menuArr = menuArr.filter(
        (menu) =>
          !menuArr.find(
            (menuSub) => menu.menuId !== menuSub.menuId && ('.' + menuSub.mpath).includes('.' + menu.menuId + '.'),
          ),
      )
    }
    return menuArr.map((menu) => menu.menuId)
  }

  /* 根据角色数组查询所有有效权限标识（排除自身停用及任一祖先停用的菜单，防禁用子树权限泄漏） */
  async getAllPermissionsByRoles(roleIdArr: number[]): Promise<string[]> {
    if (!roleIdArr || roleIdArr.length === 0) return []
    const rows: Array<{ menuId: number | string; parentId: number | string | null; status: string; perms: string | null }> =
      await this.menuRepository
        .createQueryBuilder('menu')
        .select('menu.menuId', 'menuId')
        .addSelect('menu.parentMenuId', 'parentId')
        .addSelect('menu.status', 'status')
        .addSelect('CASE WHEN MAX(role.role_id) IS NULL THEN NULL ELSE menu.perms END', 'perms')
        .leftJoin('sys_role_menu', 'rm', 'rm.menu_id = menu.menu_id')
        .leftJoin(
          'sys_role',
          'role',
          "role.role_id = rm.role_id AND role.del_flag = '0' AND role.status = '0' AND role.role_id IN (:...roleIdArr)",
          { roleIdArr },
        )
        .groupBy('menu.menuId')
        .addGroupBy('menu.parentMenuId')
        .addGroupBy('menu.status')
        .addGroupBy('menu.perms')
        .getRawMany()
    return filterEnabledMenuPermissions(
      rows.map((row) => ({
        menuId: Number(row.menuId),
        parentId: row.parentId === null || row.parentId === undefined ? null : Number(row.parentId),
        status: String(row.status ?? ''),
        perms: row.perms ?? null,
      })),
    )
  }

  /* 根据角色查询 菜单列表 */
  async getMenuList(isAdmin: boolean, roleIdArr: number[]): Promise<SysRouter[]> {
    const queryBuilder = this.menuRepository
      .createQueryBuilder('menu')
      .select('menu.menuId', 'menuId')
      .addSelect('menu.createTime', 'createTime')
      .addSelect('menu.menuName', 'menuName')
      .addSelect('menu.orderNum', 'orderNum')
      .addSelect('menu.status', 'status')
      .addSelect('menu.perms', 'perms')
      .addSelect('menu.icon', 'icon')
      .addSelect('menu.component', 'component')
      .addSelect('menu.menuType', 'menuType')
      .addSelect('menu.isFrame', 'isFrame')
      .addSelect('menu.isCache', 'isCache')
      .addSelect('menu.visible', 'visible')
      .addSelect('menu.path', 'path')
      .addSelect('menu.query', 'query')
      .addSelect('ifnull(menu.parentMenuId,0)', 'parentId')
      .andWhere("menu.menuType in ('M','C')")
      .andWhere((qb) => {
        const subQuery = qb
          .subQuery()
          .select('menu2.menu_id')
          .from(SysMenu, 'menu2')
          .where('menu2.status=1')
          .andWhere("concat('.',menu.mpath) like concat('%.',menu2.menu_id,'.%')")
          .getQuery()
        return 'not exists' + subQuery
      })
    /* 如果不是超级管理员，关联角色查询 */
    if (!isAdmin && roleIdArr) {
      queryBuilder
        .innerJoin('sys_role_menu', 'rm', 'rm.menu_id = menu.menu_id')
        .innerJoin('sys_role', 'role', 'role.role_id = rm.role_id AND role.del_flag = 0')
        .andWhere('role.status = 0 and role.role_id IN (:...roleIdArr)', {
          roleIdArr,
        })
    }
    const menuList: ReqUpdateSysMenu[] = await queryBuilder.groupBy('menu.menuId').orderBy('menu.orderNum').getRawMany()
    const menuTreeList = []
    this.sharedService.handleTree(menuList, 'menuId').forEach((item) => {
      if (item.parentId == 0) {
        if (item.menuType == 'C') {
          const obj = {
            component: 'Layout',
            hidden: false,
            path: '/',
            visible: '0',
            children: [JSON.parse(JSON.stringify(item))],
          }
          menuTreeList.push(obj)
        } else {
          item.path = '/' + item.path
          menuTreeList.push(item)
        }
      }
    })
    return this.createRouterTree(menuTreeList)
  }

  /* 生成菜单树 */
  createRouterTree(menuArr: SysMenu[]): SysRouter[] {
    const routerList: SysRouter[] = []
    menuArr.forEach((item) => {
      const router = new SysRouter()
      if (this.firstToUpper(item.path)) {
        router.name = this.firstToUpper(item.path)
      }
      router.hidden = item.visible == '0' ? false : true
      if (item.menuType == 'M' && item.isFrame == 1) {
        router.redirect = 'noRedirect'
      }
      if (item.menuType == 'M') {
        if (item.path.includes('/')) {
          router.component = 'Layout'
        } else {
          router.component = 'ParentView'
        }
      } else {
        router.component = item.component
      }
      if (item.menuType == 'M') {
        router.alwaysShow = true
      }
      router.path = item.path
      router.meta = {
        title: item.menuName,
        icon: item.icon,
        noCache: item.isCache == 0 ? false : true,
        link: item.isFrame == 0 ? item.component : null,
      }
      if (item.children && item.children.length) {
        router.children = this.createRouterTree(item.children)
      }
      routerList.push(router)
    })
    return routerList
  }

  // 首字母大写
  firstToUpper(pathStr: string) {
    const str = pathStr.replace('/', '').trim()
    if (str) {
      return str.toLowerCase().replace(str[0], str[0].toUpperCase())
    }
    return ''
  }
}

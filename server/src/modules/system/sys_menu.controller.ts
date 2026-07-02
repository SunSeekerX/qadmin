/*
https://docs.nestjs.com/controllers#controllers
*/

import { Body, Controller, Delete, Get, Param, Post, Put, Query } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import { ApiException } from 'src/common/types'
import * as decorators from 'src/common/decorators'
import { TreeDataDto } from 'src/common/base_dto'
import { UserInfoPipe } from 'src/common/pipes'
import { ReqAddSysMenuDto, ReqSysMenuListDto, ReqUpdateSysMenu, ResSysRoleMenuTreeselectDto } from './system.dto'
import { MenuService } from './sys_menu.service'

@ApiTags('菜单管理')
@Controller('system/menu')
export class MenuController {
  constructor(private readonly menuService: MenuService) {}
  /* 新增菜单 */
  @decorators.RepeatSubmit()
  @Post()
  @decorators.RequiresPermissions('system:menu:add')
  async add(@Body() reqAddMenuDto: ReqAddSysMenuDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    reqAddMenuDto.createBy = reqAddMenuDto.updateBy = userName
    await this.menuService.addOrUpdate(reqAddMenuDto)
  }

  /* 菜单列表 */
  @Get('list')
  @decorators.RequiresPermissions('system:menu:query')
  @decorators.ApiDataResponse(decorators.typeEnum.objectArr, ReqAddSysMenuDto)
  async list(@Query() reqMenuListDto: ReqSysMenuListDto) {
    const menutArr = await this.menuService.list(reqMenuListDto)
    return menutArr
  }

  /* 查询菜单树结构 */
  // 被角色分配菜单、租户套餐选菜单对话框调用，按这些场景的权限放行
  @Get('treeselect')
  @decorators.RequiresPermissions(['system:menu:query', 'system:role:query', 'system:tenant:add', 'system:tenant:edit'])
  @decorators.ApiDataResponse(decorators.typeEnum.objectArr, TreeDataDto)
  async treeselect() {
    const menuTree = await this.menuService.treeselect()
    return menuTree
  }

  /* 通过id查询列表 */
  @Get(':menuId')
  @decorators.RequiresPermissions('system:menu:query')
  @decorators.ApiDataResponse(decorators.typeEnum.object, ReqAddSysMenuDto)
  async one(@Param('menuId') menuId: number) {
    const menu = await this.menuService.findRawById(menuId)
    return menu
  }

  /* 查询除自己(包括子类)外菜单列表 */
  @Get('list/exclude/:menuId')
  @decorators.RequiresPermissions('system:menu:query')
  @decorators.ApiDataResponse(decorators.typeEnum.objectArr, ReqAddSysMenuDto)
  async outList(@Param('menuId') menuId: number) {
    const menuArr = await this.menuService.outList(menuId)
    return menuArr
  }

  /* 修改菜单 */
  @decorators.RepeatSubmit()
  @Put()
  @decorators.RequiresPermissions('system:menu:edit')
  async update(@Body() reqUpdateMenu: ReqUpdateSysMenu, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    reqUpdateMenu.updateBy = userName
    await this.menuService.addOrUpdate(reqUpdateMenu)
  }

  /* 删除菜单 */
  @Delete(':menuId')
  @decorators.RequiresPermissions('system:menu:remove')
  async delete(@Param('menuId') menuId: number) {
    const childs = await this.menuService.findChildsByParentId(menuId)
    if (childs && childs.length) throw new ApiException('该菜单下还存在其他菜单，无法删除')
    await this.menuService.delete(menuId)
  }

  /* 通过角色Id查询该角色的菜单权限 */
  // 仅被角色管理的分配菜单对话框调用，按 role:query 或 menu:query 放行
  @Get('roleMenuTreeselect/:roleId')
  @decorators.RequiresPermissions(['system:role:query', 'system:menu:query'])
  @decorators.ApiDataResponse(decorators.typeEnum.object, ResSysRoleMenuTreeselectDto)
  async roleMenuTreeselect(@Param('roleId') roleId: number): Promise<ResSysRoleMenuTreeselectDto> {
    const menus = await this.menuService.treeselect()
    const checkedKeys = await this.menuService.getCheckedKeys(roleId)
    return {
      menus,
      checkedKeys,
    }
  }
}

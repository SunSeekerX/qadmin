/*
https://docs.nestjs.com/controllers#controllers
*/

import { Body, Controller, Delete, Get, Param, Post, Put, Query, StreamableFile } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe, UserInfoPipe } from 'src/common/pipes'
import { ExcelService } from 'src/modules/common/excel.service'
import { SysUser as UserEntity, SysRole } from './system.entities'
import * as dtos from './system.dto'
import { DictService } from './sys_dict.service'
import { RoleService } from './sys_role.service'

@ApiTags('角色管理')
@Controller('system/role')
export class RoleController {
  constructor(
    private readonly roleService: RoleService,
    private readonly excelService: ExcelService,
    private readonly dictService: DictService,
  ) {}

  /* 新增角色 */
  @decorators.RepeatSubmit()
  @Post()
  @decorators.RequiresPermissions('system:role:add')
  @decorators.Log({
    title: '角色管理',
    businessType: decorators.BusinessTypeEnum.insert,
  })
  async add(@Body() reqAddRoleDto: dtos.ReqAddSysRoleDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    reqAddRoleDto.createBy = reqAddRoleDto.updateBy = userName
    await this.roleService.addOrUpdate(reqAddRoleDto)
  }

  /* 分页查询角色列表 */
  @Get('list')
  @decorators.RequiresPermissions('system:role:query')
  @decorators.ApiPaginatedResponse(SysRole)
  async list(@Query(PaginationPipe) reqRoleListDto: dtos.ReqSysRoleListDto) {
    return this.roleService.list(reqRoleListDto)
  }

  /* 通过Id 查询角色 */
  @Get(':roleId')
  @decorators.RequiresPermissions('system:role:query')
  @decorators.ApiDataResponse(decorators.typeEnum.object, SysRole)
  async one(@Param('roleId') roleId: number) {
    const role = await this.roleService.findById(roleId)
    return role
  }

  /* 编辑角色 */
  @decorators.RepeatSubmit()
  @Put()
  @decorators.RequiresPermissions('system:role:edit')
  @decorators.Log({
    title: '角色管理',
    businessType: decorators.BusinessTypeEnum.update,
  })
  async update(@Body() reqUpdateRoleDto: dtos.ReqUpdateSysRoleDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    reqUpdateRoleDto.updateBy = userName
    await this.roleService.addOrUpdate(reqUpdateRoleDto)
  }

  /* 分配数据权限 */
  @decorators.RepeatSubmit()
  @Put('dataScope')
  @decorators.RequiresPermissions('system:role:edit')
  async dataScope(@Body() reqDataScopeDto: dtos.ReqSysDataScopeDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    reqDataScopeDto.updateBy = userName
    await this.roleService.updateDataScope(reqDataScopeDto)
  }

  /* 删除角色 */
  @Delete(':roleIds')
  @decorators.RequiresPermissions('system:role:remove')
  @decorators.Log({
    title: '角色管理',
    businessType: decorators.BusinessTypeEnum.delete,
  })
  async delete(@Param('roleIds') roleIds: string, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    await this.roleService.delete(roleIds.split(','), userName)
  }

  /* 更改角色状态 */
  @decorators.RepeatSubmit()
  @Put('changeStatus')
  @decorators.RequiresPermissions('system:role:edit')
  async changeStatus(
    @Body() reqChangeStatusDto: dtos.ReqSysRoleChangeStatusDto,
    @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string,
  ) {
    await this.roleService.changeStatus(reqChangeStatusDto.roleId, reqChangeStatusDto.status, userName)
  }

  /* 导出角色列表 */
  @decorators.RepeatSubmit()
  @Post('export')
  @decorators.RequiresPermissions('system:role:export')
  @decorators.Keep()
  @decorators.Log({
    title: '角色管理',
    businessType: decorators.BusinessTypeEnum.export,
    isSaveResponseData: false,
  })
  async export(@Body(PaginationPipe) reqRoleListDto: dtos.ReqSysRoleListDto) {
    const { rows } = await this.roleService.list(reqRoleListDto)
    const file = await this.excelService.export(SysRole, rows, (dictType) => this.dictService.getDictDataByDictType(dictType))
    return new StreamableFile(file)
  }

  /* 分页获取角色下的用户列表 */
  @Get('authUser/allocatedList')
  @decorators.RequiresPermissions('system:role:query')
  @decorators.ApiPaginatedResponse(UserEntity)
  async allocatedList(@Query() reqAllocatedListDto: dtos.ReqSysAllocatedListDto) {
    return this.roleService.allocatedListByRoleId(reqAllocatedListDto)
  }

  /* 单个取消用户角色授权 */
  @decorators.RepeatSubmit()
  @Put('authUser/cancel')
  @decorators.RequiresPermissions('system:role:edit')
  async cancel(@Body() reqCancelDto: dtos.ReqSysCancelDto) {
    const userIdArr = [reqCancelDto.userId]
    await this.roleService.cancel(reqCancelDto.roleId, userIdArr)
  }

  /* 批量取消用户角色授权 */
  @decorators.RepeatSubmit()
  @Put('authUser/cancelAll')
  @decorators.RequiresPermissions('system:role:edit')
  async cancelAll(@Query() reqCancelAllDto: dtos.ReqSysCancelAllDto) {
    const userIdArr = reqCancelAllDto.userIds.split(',')
    await this.roleService.cancel(reqCancelAllDto.roleId, userIdArr)
  }

  /* 分页获取该角色下不存在的用户列表 */
  @Get('authUser/unallocatedList')
  @decorators.RequiresPermissions('system:role:query')
  async unallocatedList(@Query() reqAllocatedListDto: dtos.ReqSysAllocatedListDto) {
    return this.roleService.allocatedListByRoleId(reqAllocatedListDto, true)
  }

  /* 给角色分配用户 */
  @decorators.RepeatSubmit()
  @Put('authUser/selectAll')
  @decorators.RequiresPermissions('system:role:edit')
  async selectAll(@Query() reqCancelAllDto: dtos.ReqSysCancelAllDto) {
    const userIdArr = reqCancelAllDto.userIds.split(',')
    await this.roleService.selectAll(reqCancelAllDto.roleId, userIdArr)
  }
}

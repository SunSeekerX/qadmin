/*
https://docs.nestjs.com/controllers#controllers
*/

import { Body, Controller, Delete, Get, Param, Post, Put, Query } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import { ApiException } from 'src/common/types'
import * as decorators from 'src/common/decorators'
import { TreeDataDto } from 'src/common/base_dto'
import { UserInfoPipe } from 'src/common/pipes'
import { DeptService } from './sys_dept.service'
import { ReqAddSysDeptDto, ReqSysDeptListDto, ReqUpdateSysDept, ResSysRoleDeptTreeselectDto } from './system.dto'

@ApiTags('部门管理')
@Controller('system/dept')
export class DeptController {
  constructor(private readonly deptService: DeptService) {}

  /* 新增部门 */
  @decorators.RepeatSubmit()
  @Post()
  @decorators.RequiresPermissions('system:dept:add')
  @decorators.Log({
    title: '部门管理',
    businessType: decorators.BusinessTypeEnum.insert,
  })
  async add(@Body() reqAddDeptDto: ReqAddSysDeptDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    reqAddDeptDto.createBy = reqAddDeptDto.updateBy = userName
    await this.deptService.addOrUpdate(reqAddDeptDto)
  }

  /* 部门列表 */
  @Get('list')
  @decorators.RequiresPermissions('system:dept:query')
  @decorators.ApiDataResponse(decorators.typeEnum.objectArr, ReqAddSysDeptDto)
  async list(@Query() reqDeptListDto: ReqSysDeptListDto) {
    const deptArr = await this.deptService.list(reqDeptListDto)
    return deptArr
  }

  /* 获取部门树结构 */
  // 仅被用户新增/编辑表单(userDeptTreeSelect)调用，按 dept:query 或 user:add/edit 放行
  @Get('treeselect')
  @decorators.RequiresPermissions(['system:dept:query', 'system:user:add', 'system:user:edit'])
  @decorators.ApiDataResponse(decorators.typeEnum.objectArr, TreeDataDto)
  async treeselect(@decorators.DataScopeSql() dataScopeSql: string) {
    const deptTree = await this.deptService.treeselectByOrg(dataScopeSql)
    return deptTree
  }

  /* 通过id查询部门 */
  @Get(':deptId')
  @decorators.RequiresPermissions('system:dept:query')
  @decorators.ApiDataResponse(decorators.typeEnum.object, ReqAddSysDeptDto)
  async one(@Param('deptId') deptId: number) {
    const dept = await this.deptService.findRawById(deptId)
    return dept
  }

  /* 查询除自己(包括子类)外部门列表 */
  @Get('list/exclude/:deptId')
  @decorators.RequiresPermissions('system:dept:query')
  @decorators.ApiDataResponse(decorators.typeEnum.objectArr, ReqAddSysDeptDto)
  async outList(@Param('deptId') deptId: number) {
    const deptArr = await this.deptService.outList(deptId)
    return deptArr
  }

  /* 修改部门 */
  @decorators.RepeatSubmit()
  @Put()
  @decorators.RequiresPermissions('system:dept:edit')
  @decorators.Log({
    title: '部门管理',
    businessType: decorators.BusinessTypeEnum.update,
  })
  async update(@Body() reqUpdateDept: ReqUpdateSysDept, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    reqUpdateDept.updateBy = userName
    await this.deptService.addOrUpdate(reqUpdateDept)
  }

  /* 删除部门 */
  @Delete(':deptId')
  @decorators.RequiresPermissions('system:dept:remove')
  @decorators.Log({
    title: '部门管理',
    businessType: decorators.BusinessTypeEnum.delete,
  })
  async delete(@Param('deptId') deptId: string, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    const childs = await this.deptService.findChildsByParentId(deptId)
    if (childs && childs.length) throw new ApiException('该部门下还存在其他部门，无法删除')
    await this.deptService.delete(deptId, userName)
  }

  /* 通过角色Id查询该角色的数据权限 */
  // 仅被角色管理的数据权限对话框调用，按 role:query 或 dept:query 放行
  @Get('roleDeptTreeselect/:roleId')
  @decorators.RequiresPermissions(['system:role:query', 'system:dept:query'])
  @decorators.ApiDataResponse(decorators.typeEnum.object, ResSysRoleDeptTreeselectDto)
  async roleDeptTreeselect(@Param('roleId') roleId: number): Promise<ResSysRoleDeptTreeselectDto> {
    const depts = await this.deptService.treeselect()
    const checkedKeys = await this.deptService.getCheckedKeys(roleId)
    return {
      depts,
      checkedKeys,
    }
  }
}

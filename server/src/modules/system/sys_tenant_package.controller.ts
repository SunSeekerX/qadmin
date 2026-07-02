import { Body, Controller, Delete, Get, Param, Post, Put, Query, ParseArrayPipe, UseGuards } from '@nestjs/common'
import { ApiBearerAuth, ApiTags, ApiOperation } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe, UserInfoPipe } from 'src/common/pipes'
import { TenantService } from './sys_tenant.service'
import { TenantPackageService } from './sys_tenant_package.service'
import { PlatformAdminGuard } from './sys_tenant_platform_admin.guard'
import * as dtos from './system.dto'

@ApiTags('租户套餐管理')
@ApiBearerAuth()
@decorators.TenantIgnore()
@UseGuards(PlatformAdminGuard)
@Controller('system/tenant-package')
export class TenantPackageController {
  constructor(
    private readonly packageService: TenantPackageService,
    private readonly tenantService: TenantService,
  ) {}

  /* 启用套餐列表，新增/编辑租户时下拉用 */
  @Get('enabled-list')
  @ApiOperation({ summary: '启用套餐列表' })
  async enabledList() {
    return this.packageService.listEnabled()
  }

  @Get('list')
  @decorators.RequiresPermissions('system:tenant:query')
  @ApiOperation({ summary: '分页查询套餐' })
  async list(@Query(PaginationPipe) dto: dtos.ReqSysPackageListDto) {
    return this.packageService.list(dto)
  }

  @Get(':id')
  @decorators.RequiresPermissions('system:tenant:query')
  @ApiOperation({ summary: '套餐详情' })
  async get(@Param('id') id: number) {
    return this.packageService.findById(id)
  }

  @Post()
  @decorators.RequiresPermissions('system:tenant:add')
  @decorators.Log({ title: '租户套餐', businessType: decorators.BusinessTypeEnum.insert })
  @ApiOperation({ summary: '新增套餐' })
  async add(@Body() dto: dtos.ReqAddSysPackageDto) {
    await this.packageService.addPackage(dto)
  }

  @Put()
  @decorators.RequiresPermissions('system:tenant:edit')
  @decorators.Log({ title: '租户套餐', businessType: decorators.BusinessTypeEnum.update })
  @ApiOperation({ summary: '编辑套餐' })
  async update(@Body() dto: dtos.ReqUpdateSysPackageDto) {
    await this.packageService.updatePackage(dto, (packageId, menuIds) => this.tenantService.onPackageMenuChange(packageId, menuIds))
  }

  @Delete(':ids')
  @decorators.RequiresPermissions('system:tenant:remove')
  @decorators.Log({ title: '租户套餐', businessType: decorators.BusinessTypeEnum.delete })
  @ApiOperation({ summary: '删除套餐' })
  async delete(
    @Param('ids', new ParseArrayPipe({ items: Number, separator: ',' })) ids: number[],
    @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string,
  ) {
    await this.packageService.delete(ids, userName, (packageId) => this.tenantService.countByPackageId(packageId))
  }
}

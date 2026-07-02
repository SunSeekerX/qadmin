import { Body, Controller, Delete, Get, Param, Post, Put, Query, ParseArrayPipe, UseGuards } from '@nestjs/common'
import { Throttle } from '@nestjs/throttler'
import { ApiBearerAuth, ApiTags, ApiOperation } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe, UserInfoPipe } from 'src/common/pipes'
import { TenantService } from './sys_tenant.service'
import { PlatformAdminGuard } from './sys_tenant_platform_admin.guard'
import * as dtos from './system.dto'

@ApiTags('租户管理')
@ApiBearerAuth()
@decorators.TenantIgnore()
@UseGuards(PlatformAdminGuard)
@Controller('system/tenant')
export class TenantController {
  constructor(private readonly tenantService: TenantService) {}

  /* 启用租户列表，登录前下拉用，公开 */
  @decorators.Public()
  @Get('simple-list')
  @ApiOperation({ summary: '启用租户列表（登录下拉）' })
  async simpleList() {
    const list = await this.tenantService.getSimpleList()
    return list
  }

  /* 按域名取启用租户编号，登录页自动定位，公开（须在 :id 路由前声明） */
  @decorators.Public()
  @Get('get-id-by-website')
  @ApiOperation({ summary: '按域名取租户编号（登录自动定位）' })
  async getIdByWebsite(@Query('website') website: string) {
    return this.tenantService.getTenantIdByWebsite(website)
  }

  /* 按租户名取启用租户编号，公开（须在 :id 路由前声明） */
  @decorators.Public()
  @Get('get-id-by-name')
  @ApiOperation({ summary: '按租户名取租户编号' })
  async getIdByName(@Query('name') name: string) {
    return this.tenantService.getTenantIdByName(name)
  }

  /* 租户自助注册，公开（图形验证码 + 严格限流防滥用） */
  @decorators.Public()
  @Throttle({ default: { limit: 5, ttl: 60000 } })
  @Post('register')
  @ApiOperation({ summary: '租户自助注册' })
  async register(@Body() dto: dtos.ReqRegisterSysTenantDto) {
    await this.tenantService.registerTenant(dto)
  }

  @Get('list')
  @decorators.RequiresPermissions('system:tenant:query')
  @ApiOperation({ summary: '分页查询租户' })
  async list(@Query(PaginationPipe) dto: dtos.ReqSysTenantListDto) {
    return this.tenantService.list(dto)
  }

  @Get(':id')
  @decorators.RequiresPermissions('system:tenant:query')
  @ApiOperation({ summary: '租户详情' })
  async get(@Param('id') id: number) {
    return this.tenantService.findById(id)
  }

  @Post()
  @decorators.RequiresPermissions('system:tenant:add')
  @decorators.Log({ title: '租户管理', businessType: decorators.BusinessTypeEnum.insert })
  @ApiOperation({ summary: '新增租户' })
  async add(@Body() dto: dtos.ReqAddSysTenantDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    await this.tenantService.createTenant(dto, userName)
  }

  @Put()
  @decorators.RequiresPermissions('system:tenant:edit')
  @decorators.Log({ title: '租户管理', businessType: decorators.BusinessTypeEnum.update })
  @ApiOperation({ summary: '编辑租户' })
  async update(@Body() dto: dtos.ReqUpdateSysTenantDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    await this.tenantService.updateTenant(dto, userName)
  }

  @Delete(':ids')
  @decorators.RequiresPermissions('system:tenant:remove')
  @decorators.Log({ title: '租户管理', businessType: decorators.BusinessTypeEnum.delete })
  @ApiOperation({ summary: '删除租户' })
  async delete(
    @Param('ids', new ParseArrayPipe({ items: Number, separator: ',' })) ids: number[],
    @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string,
  ) {
    await this.tenantService.deleteTenant(ids, userName)
  }
}

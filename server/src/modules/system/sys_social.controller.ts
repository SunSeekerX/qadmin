import { Body, Controller, Delete, Get, Param, Post, Put, Query, Req, ParseArrayPipe } from '@nestjs/common'
import { ApiBearerAuth, ApiTags, ApiOperation } from '@nestjs/swagger'
import { Request } from 'express'

import * as decorators from 'src/common/decorators'
import { PaginationPipe } from 'src/common/pipes'
import { LoginService } from 'src/modules/login/login.service'
import { SocialService } from './sys_social.service'
import * as dtos from './system.dto'

@ApiTags('社交登录')
@ApiBearerAuth()
@Controller('system/social')
export class SocialController {
  constructor(
    private readonly socialService: SocialService,
    private readonly loginService: LoginService,
  ) {}

  @decorators.Public()
  @Get('authorize-url')
  @ApiOperation({ summary: '获取授权跳转地址' })
  async authorizeUrl(@Query('type') type: string, @Query('redirectUri') redirectUri: string, @Query('state') state: string) {
    return this.socialService.buildAuthorizeUrl(type, redirectUri, state)
  }

  @decorators.Public()
  @Post('login')
  @ApiOperation({ summary: '社交登录（未绑定返回 bound:false，前端引导账号密码绑定）' })
  async login(@Body() dto: dtos.ReqSysSocialLoginDto, @Req() req: Request) {
    const userId = await this.socialService.resolveLoginUser(dto.type, dto.code, dto.redirectUri)
    if (!userId) return { bound: false }
    return this.loginService.issueTokenForSocial(req, userId)
  }

  @Post('bind')
  @decorators.Log({ title: '社交账号绑定', businessType: decorators.BusinessTypeEnum.grant })
  @ApiOperation({ summary: '绑定第三方账号到当前用户' })
  async bind(@Body() dto: dtos.ReqSysSocialBindDto, @decorators.User(decorators.UserEnum.userId) userId: number) {
    await this.socialService.bind(userId, dto.type, dto.code, dto.redirectUri)
  }

  @Delete('unbind/:type')
  @ApiOperation({ summary: '解绑第三方账号' })
  async unbind(@Param('type') type: string, @decorators.User(decorators.UserEnum.userId) userId: number) {
    await this.socialService.unbind(userId, type)
  }

  @Get('my-binds')
  @ApiOperation({ summary: '我的社交绑定列表' })
  async myBinds(@decorators.User(decorators.UserEnum.userId) userId: number) {
    return this.socialService.myBinds(userId)
  }

  // ========== 客户端配置 ==========

  @Get('client/list')
  @decorators.RequiresPermissions('system:social-client:query')
  @ApiOperation({ summary: '分页查询客户端' })
  async clientList(@Query(PaginationPipe) dto: dtos.ReqSysSocialClientListDto) {
    return this.socialService.clientList(dto)
  }

  @Get('client/:id')
  @decorators.RequiresPermissions('system:social-client:query')
  @ApiOperation({ summary: '客户端详情' })
  async clientDetail(@Param('id') id: number) {
    return this.socialService.findClientById(id)
  }

  @Post('client')
  @decorators.RequiresPermissions('system:social-client:add')
  @decorators.Log({ title: '社交客户端', businessType: decorators.BusinessTypeEnum.insert })
  @ApiOperation({ summary: '新增客户端' })
  async addClient(@Body() dto: dtos.ReqAddSysSocialClientDto) {
    await this.socialService.addClient(dto)
  }

  @Put('client')
  @decorators.RequiresPermissions('system:social-client:edit')
  @decorators.Log({ title: '社交客户端', businessType: decorators.BusinessTypeEnum.update })
  @ApiOperation({ summary: '编辑客户端' })
  async updateClient(@Body() dto: dtos.ReqUpdateSysSocialClientDto) {
    await this.socialService.updateClient(dto)
  }

  @Delete('client/:ids')
  @decorators.RequiresPermissions('system:social-client:remove')
  @ApiOperation({ summary: '删除客户端' })
  async deleteClient(@Param('ids', new ParseArrayPipe({ items: Number, separator: ',' })) ids: number[]) {
    await this.socialService.deleteClient(ids)
  }
}

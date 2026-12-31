import { Body, Controller, Get, Post, Query, Req, UseGuards, Headers } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'
import { Request } from 'express'

import * as decorators from 'src/common/decorators'
import { LocalAuthGuard } from 'src/common/guards'
import { SysRouter } from '../system/system.dto'
import { ReqLoginDto } from './login.dto'
import { ResImageCaptchaDto, ResLoginDto } from './login.dto'
import { LoginService } from './login.service'
@ApiTags('登录')
@Controller()
export class LoginController {
  constructor(private readonly loginService: LoginService) {}

  /* 获取图片验证码 */
  @Get('captchaImage')
  @decorators.Public()
  async captchaImage(@Req() req: Request, @Query('scene') scene?: string): Promise<ResImageCaptchaDto> {
    // scene=register：租户自助注册强制下发验证码（防滥用）；其余场景按登录失败次数判定
    return await this.loginService.createImageCaptcha(req, scene === 'register')
  }

  /* 是否需要验证码（同 IP 登录失败达阈值才需要），登录页据此决定是否显示 */
  @Get('check-captcha-required')
  @decorators.Public()
  async checkCaptchaRequired(@Req() req: Request) {
    return await this.loginService.checkCaptchaRequired(req)
  }

  /* 用户登录 */
  @Post('login')
  @decorators.Public()
  @UseGuards(LocalAuthGuard)
  async login(@Body() reqLoginDto: ReqLoginDto, @Req() req: Request): Promise<ResLoginDto> {
    return await this.loginService.login(req)
  }

  @Post('session/heartbeat')
  sessionHeartbeat(@Req() req: Request & { user: { session: { idleExpireAt: number; maxExpireAt: number } } }) {
    return req.user.session
  }

  /* 获取用户信息 */
  @Get('getInfo')
  async getInfo(@decorators.User(decorators.UserEnum.userId) userId: number) {
    return await this.loginService.getInfo(userId)
  }

  /* 获取用户路由信息 */
  @Get('getRouters')
  @decorators.ApiDataResponse(decorators.typeEnum.objectArr, SysRouter)
  async getRouters(@decorators.User(decorators.UserEnum.userId) userId: number) {
    const router = await this.loginService.getRouterByUser(userId)
    return router
  }

  /* 退出登录 */
  @decorators.Public()
  @Post('logout')
  async logout(@Headers('Authorization') authorization: string) {
    if (authorization) {
      const token = authorization.slice(7)
      await this.loginService.logout(token)
    }
  }
}

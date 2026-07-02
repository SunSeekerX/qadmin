import { Injectable } from '@nestjs/common'
import { PassportStrategy } from '@nestjs/passport'
import { ModuleRef } from '@nestjs/core'
import { ExtractJwt, Strategy as JwtStrategyBase } from 'passport-jwt'
import { Strategy as LocalStrategyBase } from 'passport-local'

import { Payload } from 'src/modules/login/login.interface'
import { ReqLoginDto } from 'src/modules/login/login.dto'
import { SharedService } from 'src/shared/shared.service'
import { bizError } from 'src/common/i18n/error_code'
import * as tenantContext from 'src/common/tenant_context'
import { TenantService } from 'src/modules/system/sys_tenant.service'
import { AuthService } from './sys_auth.service'
import { jwtConstants } from './sys_auth.constants'

@Injectable()
export class JwtStrategy extends PassportStrategy(JwtStrategyBase) {
  constructor(private readonly authService: AuthService) {
    super({
      jwtFromRequest: ExtractJwt.fromAuthHeaderAsBearerToken(),
      ignoreExpiration: false,
      secretOrKey: jwtConstants.secret,
      passReqToCallback: true,
    })
  }

  async validate(request: Request, payload: Payload) {
    const { userId, pv, tenantId } = payload
    const token = (request.headers as any).authorization.slice(7)
    const realTenantId = await this.authService.validateToken(userId, pv, token, tenantId)
    return { userId, tenantId: realTenantId }
  }
}

@Injectable()
export class LocalStrategy extends PassportStrategy(LocalStrategyBase) {
  private tenantService: TenantService
  constructor(
    private readonly authService: AuthService,
    private readonly sharedService: SharedService,
    private readonly moduleRef: ModuleRef,
  ) {
    super({
      usernameField: 'username',
      passwordField: 'password',
      passReqToCallback: true,
    })
  }

  async validate(request, username: string, password: string): Promise<any> {
    const body: ReqLoginDto = request.body
    const ip = this.sharedService.getReqIP(request)
    if (tenantContext.isEnabled()) {
      const tenantId = tenantContext.getTenantId()
      if (tenantId === undefined) {
        throw bizError('TENANT_MISSING')
      }
      if (!this.tenantService) {
        this.tenantService = this.moduleRef.get(TenantService, { strict: false })
      }
      await this.tenantService.validTenant(tenantId)
    }
    const needCaptcha = await this.authService.checkCaptchaRequired(ip)
    if (needCaptcha) {
      await this.authService.checkImgCaptcha(body.uuid, body.code)
    }
    try {
      const user = await this.authService.validateUser(username, password)
      await this.authService.resetLoginAttempts(ip)
      return user
    } catch (e) {
      await this.authService.incrementLoginAttempts(ip)
      throw e
    }
  }
}

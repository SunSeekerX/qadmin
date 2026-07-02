import { Injectable, CanActivate, ExecutionContext } from '@nestjs/common'
import { Reflector } from '@nestjs/core'

import * as constants from 'src/common/constants'
import { ApiException } from 'src/common/types'

// 平台超管 Guard：仅系统租户（tenantId=0）可访问租户/套餐管理接口
// 防止租户管理员（即使本租户内是 admin）越权操作平台级资源
@Injectable()
export class PlatformAdminGuard implements CanActivate {
  constructor(private readonly reflector: Reflector) {}

  canActivate(context: ExecutionContext): boolean {
    const isPublic = this.reflector.getAllAndOverride<boolean>(constants.PUBLIC_KEY, [context.getHandler(), context.getClass()])
    if (isPublic) return true
    const request = context.switchToHttp().getRequest()
    const tenantId = request.user?.tenantId
    if (tenantId !== 0) throw new ApiException('仅平台超级管理员可操作', 403)
    return true
  }
}

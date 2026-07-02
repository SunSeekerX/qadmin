import { Injectable, CanActivate, ExecutionContext } from '@nestjs/common'
import { Reflector, ModuleRef } from '@nestjs/core'

import * as constants from 'src/common/constants'
import { ApiException } from 'src/common/types'
import * as tenantContext from 'src/common/tenant_context'
import { TenantService } from './sys_tenant.service'

// 租户安全 Guard，等价芋道 TenantSecurityWebFilter
// 放在 JwtAuthGuard 之后（需 request.user）
// 1. 登录用户：header 无 tenantId 用 JWT 回填；header 与 JWT 不一致 → 403
// 2. 平台超管（tenantId=0）：允许带任意 tenant-id 跨租户访问
// 3. 校验租户合法（存在/未禁用/未过期）
// 4. @Public / @TenantIgnore 跳过
@Injectable()
export class TenantSecurityGuard implements CanActivate {
  private tenantService: TenantService
  constructor(
    private readonly reflector: Reflector,
    private readonly moduleRef: ModuleRef,
  ) {}

  async canActivate(context: ExecutionContext): Promise<boolean> {
    // 多租户关闭：整站单租户，跳过所有租户校验
    if (!tenantContext.isEnabled()) return true

    const isPublic = this.reflector.getAllAndOverride<boolean>(constants.PUBLIC_KEY, [context.getHandler(), context.getClass()])
    const isTenantIgnore = this.reflector.getAllAndOverride<boolean>(constants.TENANT_IGNORE_KEY, [context.getHandler(), context.getClass()])
    if (isPublic) return true
    // @TenantIgnore：真正切到忽略模式，让本请求后续查询跳过租户过滤（等价芋道 TenantUtils.executeIgnore）
    if (isTenantIgnore) {
      tenantContext.setIgnore(true)
      return true
    }

    const request = context.switchToHttp().getRequest()
    const user = request.user
    if (!user) return true // 未登录场景由 JwtAuthGuard 处理

    const jwtTenantId = user.tenantId
    const headerTenantId = tenantContext.getTenantId()

    // 懒解析 TenantService（避免 SharedModule 循环依赖）
    if (!this.tenantService) {
      this.tenantService = this.moduleRef.get(TenantService, { strict: false })
    }

    // 平台超管（系统租户 0）：可跨租户。
    // - header 缺失：显式回填为 0，落到系统租户范围，避免上下文 undefined 导致全量无过滤
    // - header 指定了租户：校验目标租户合法（存在/未停用/未过期），防止在非法租户号上下文写出孤儿数据
    if (jwtTenantId === 0) {
      if (headerTenantId === undefined) {
        tenantContext.setTenantId(0)
      } else if (headerTenantId !== 0) {
        await this.tenantService.validTenant(headerTenantId)
      }
      return true
    }

    // 普通租户用户：
    // - header 缺失：用 JWT 的 tenantId 回填上下文，保证查询被正确过滤
    // - header 与 JWT 不一致：越权
    if (headerTenantId === undefined) {
      tenantContext.setTenantId(jwtTenantId)
    } else if (headerTenantId !== jwtTenantId) {
      throw new ApiException('无权访问该租户的数据', 403)
    }

    // 校验租户合法
    await this.tenantService.validTenant(jwtTenantId)
    return true
  }
}


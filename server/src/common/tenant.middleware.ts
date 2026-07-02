import { Injectable, NestMiddleware } from '@nestjs/common'
import { Request, Response, NextFunction } from 'express'

import * as tenantContext from './tenant_context'

// 租户上下文中间件，等价芋道 TenantContextWebFilter
// 从 header tenant-id 取号，用 runWithTenant 包裹后续链路
// 必须置于所有路由之前
@Injectable()
export class TenantMiddleware implements NestMiddleware {
  use(req: Request, res: Response, next: NextFunction) {
    // 多租户关闭：统一落系统租户 0 并忽略过滤，整站退化为单租户
    if (!tenantContext.isEnabled()) {
      return tenantContext.runWithStore(0, () => {
        tenantContext.setIgnore(true)
        next()
      })
    }
    const raw = req.headers['tenant-id']
    const parsed = raw !== undefined ? Number(raw) : undefined
    const tenantId = parsed !== undefined && Number.isFinite(parsed) ? parsed : undefined
    // 始终建立可变 store：header 缺失时 tenantId 为 undefined，由 TenantSecurityGuard 从 JWT 回填
    tenantContext.runWithStore(tenantId, () => next())
  }
}

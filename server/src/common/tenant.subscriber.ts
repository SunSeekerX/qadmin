import { EventSubscriber, EntitySubscriberInterface, InsertEvent, LoadEvent } from 'typeorm'

import { TenantBaseEntity } from './tenant_base_entity'
import { ApiException } from './types'
import * as tenantContext from './tenant_context'

// 全局租户写入兜底，等价芋道在 INSERT 时自动填 tenant_id
// 局限：拦不到 QueryBuilder.insert() 和 save(plainObject) 中非实体实例的情况
// 这些场景必须在 service 里手动设 tenantId，本订阅器只是双保险
@EventSubscriber()
export class TenantSubscriber implements EntitySubscriberInterface {
  beforeInsert(event: InsertEvent<any>) {
    const entity = event.entity
    if (!(entity instanceof TenantBaseEntity)) return
    if (tenantContext.isIgnore()) return
    if (entity.tenantId === undefined || entity.tenantId === null) {
      const tenantId = tenantContext.getTenantId()
      if (tenantId !== undefined) entity.tenantId = tenantId
    }
  }

  // 读取安全网：加载到的隔离实体若 tenant_id 与当前上下文不符直接抛错（fail-closed）
  // 弥补查询过滤半自动的短板——service 漏写 applyTenant 时，越界数据在出库时被拦下而非静默泄漏
  // 局限：部分列查询未取 tenant_id 时无法校验（entity.tenantId 为 undefined），跳过不误杀
  afterLoad(entity: any, _event?: LoadEvent<any>) {
    if (!(entity instanceof TenantBaseEntity)) return
    if (tenantContext.isIgnore()) return
    const ctxTenantId = tenantContext.getTenantId()
    if (ctxTenantId === undefined) return
    if (entity.tenantId === undefined || entity.tenantId === null) return
    if (entity.tenantId !== ctxTenantId) {
      throw new ApiException(`租户数据越界（期望租户 ${ctxTenantId}，实际 ${entity.tenantId}）`, 403)
    }
  }
}

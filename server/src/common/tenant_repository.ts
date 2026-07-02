import { SelectQueryBuilder, UpdateQueryBuilder, ObjectLiteral } from 'typeorm'

import * as tenantContext from './tenant_context'

// 租户感知查询 helper（非强制，给改造现有裸查询提供统一工具）
// 定位：不假装自动生效，service 改造时显式调用

// 给 QueryBuilder 追加 alias.tenant_id = :tenantId（isIgnore 时跳过）
export const applyTenant = <T extends ObjectLiteral>(qb: SelectQueryBuilder<T>, alias: string): SelectQueryBuilder<T> => {
  if (tenantContext.isIgnore()) return qb
  const tenantId = tenantContext.getTenantId()
  if (tenantId === undefined) return qb
  return qb.andWhere(`${alias}.tenant_id = :__tenantId`, { __tenantId: tenantId })
}

// 给 UpdateQueryBuilder 追加 tenant_id 条件（防跨租户改/删）
export const applyTenantToUpdate = <T extends ObjectLiteral>(qb: UpdateQueryBuilder<T>): UpdateQueryBuilder<T> => {
  if (tenantContext.isIgnore()) return qb
  const tenantId = tenantContext.getTenantId()
  if (tenantId === undefined) return qb
  return qb.andWhere(`tenant_id = :__tenantId`, { __tenantId: tenantId })
}

// 返回 FindOptionsWhere 的 tenant 片段，展开进 where 对象使用
// 用法：where: { ...tenantWhere(), delFlag: '0' }
export const tenantWhere = (): { tenantId?: number } => {
  if (tenantContext.isIgnore()) return {}
  const tenantId = tenantContext.getTenantId()
  if (tenantId === undefined) return {}
  return { tenantId }
}

// 同租户校验：传入对象的 tenantId 必须等于当前租户，否则抛错（防跨租户绑定）
// isIgnore 或平台超管上下文跳过
export const assertSameTenant = (entities: { tenantId?: number }[], message: string): void => {
  if (tenantContext.isIgnore()) return
  const tenantId = tenantContext.getTenantId()
  if (tenantId === undefined) return
  for (const entity of entities) {
    if (entity && entity.tenantId !== tenantId) throw new Error(message)
  }
}

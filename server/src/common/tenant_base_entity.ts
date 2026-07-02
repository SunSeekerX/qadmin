import { Column } from 'typeorm'
import { ApiHideProperty } from '@nestjs/swagger'

import { BaseEntity } from './base_entity'

// 租户基类实体，等价芋道 TenantBaseDO
// 需要按租户隔离的实体（user/role/dept/post 等）继承它
export class TenantBaseEntity extends BaseEntity {
  @Column({ name: 'tenant_id', comment: '租户编号', default: 0 }) @ApiHideProperty() tenantId: number
}

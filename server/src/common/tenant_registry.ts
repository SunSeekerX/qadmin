import { Injectable, Logger, OnApplicationBootstrap } from '@nestjs/common'
import { InjectDataSource } from '@nestjs/typeorm'
import { DataSource } from 'typeorm'

import { TenantBaseEntity } from './tenant_base_entity'
import * as tenantContext from './tenant_context'

// 租户隔离表自检，等价芋道 ignore-tables 配置 + 启动校验
// 单一事实来源 = 实体是否继承 TenantBaseEntity；本检查只读 TypeORM 元数据，不碰 DDL
@Injectable()
export class TenantSchemaChecker implements OnApplicationBootstrap {
  private readonly logger = new Logger('TenantSchema')

  constructor(@InjectDataSource() private readonly dataSource: DataSource) {}

  onApplicationBootstrap() {
    if (!tenantContext.isEnabled()) {
      this.logger.warn('多租户已关闭（TENANT_ENABLE=false），整站按单租户运行')
      return
    }
    const isolated: string[] = []
    const inconsistent: string[] = []
    for (const meta of this.dataSource.entityMetadatas) {
      const target = meta.target
      const extendsTenant = typeof target === 'function' && target.prototype instanceof TenantBaseEntity
      // 隔离列语义上是标记归属的普通列；主键 tenant_id 是租户表自身的编号标识（如 sys_tenant），不算隔离列
      const hasTenantColumn = meta.columns.some((column) => column.databaseName === 'tenant_id' && !column.isPrimary)
      if (extendsTenant) {
        isolated.push(meta.tableName)
        // 继承基类却没 tenant_id 列：基类定义本应保证，留作硬校验拦配置错误
        if (!hasTenantColumn) throw new Error(`[TenantSchema] 表 ${meta.tableName} 继承 TenantBaseEntity 但缺少 tenant_id 列`)
      } else if (hasTenantColumn) {
        // 有 tenant_id 列却没继承基类：拿不到 subscriber 自动填充与 afterLoad 安全网，属隔离边界漏配
        inconsistent.push(meta.tableName)
      }
    }
    this.logger.log(`租户隔离表（${isolated.length}）：${isolated.sort().join(', ')}`)
    if (inconsistent.length) {
      this.logger.warn(`以下表有 tenant_id 列但未继承 TenantBaseEntity，不受隔离保护：${inconsistent.join(', ')}`)
    }
  }
}

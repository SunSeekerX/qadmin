import { Column, Entity, PrimaryColumn } from 'typeorm'

import { BaseEntity } from 'src/common/base_entity'

@Entity({ name: 'mon_api_access_config' })
export class ApiAccessConfigEntity extends BaseEntity {
  @PrimaryColumn({ type: 'tinyint', unsigned: true }) id: number
  @Column({ type: 'text' }) value: string
}

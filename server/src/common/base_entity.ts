import { IsOptional, IsString } from 'class-validator'
import { Column } from 'typeorm'
import { ApiHideProperty } from '@nestjs/swagger'

import { Excel } from 'src/modules/common/excel.decorator'
import { ExcelTypeEnum } from 'src/modules/common/excel.enum'

// [人工决策-2026-06-21 13:42:45] base_entity 对齐 llysc：移除自动时间戳机制(原 @CreateDateColumn/@UpdateDateColumn/@VersionColumn)+version 字段，时间改由各写入点显式设(INSERT 设 create/updateTime，UPDATE 设 updateTime)；DB version 列需人工删除或给默认值，否则 NOT NULL 无默认会致 insert 失败
export class BaseEntity {
  @Column({ name: 'create_time', comment: '创建时间', type: 'datetime', nullable: true }) @ApiHideProperty() @Excel({ name: '创建时间', type: ExcelTypeEnum.EXPORT, dateFormat: 'yyyy-MM-dd HH:mm:ss', sort: 100 }) createTime: Date | string
  @Column({ name: 'update_time', comment: '更新时间', type: 'datetime', nullable: true }) @ApiHideProperty() updateTime: Date | string
  @Column({ name: 'create_by', comment: '创建人', length: 30, default: '' }) @ApiHideProperty() @Excel({ name: '创建人', type: ExcelTypeEnum.EXPORT, sort: 101 }) createBy: string
  @Column({ name: 'update_by', comment: '更新人', length: 30, default: '' }) @ApiHideProperty() updateBy: string
  @Column({ name: 'remark', comment: '备注', default: '' }) @IsOptional() @IsString() @Excel({ name: '备注', sort: 102 }) remark?: string
}

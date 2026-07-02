import { Type } from 'class-transformer'
import { IsNumber, IsOptional, IsString } from 'class-validator'
import { Column, Entity, PrimaryGeneratedColumn } from 'typeorm'

import { BaseEntity } from 'src/common/base_entity'

@Entity({ name: 'biz_isay' })
export class BizIsay extends BaseEntity {
  @PrimaryGeneratedColumn({ comment: '主键ID' }) @Type() @IsNumber() id: number
  @Column({ comment: '内容(Markdown)', type: 'text' }) @IsString() content: string
  @Column({ comment: '状态（0发布 1隐藏）', type: 'char', length: 1, default: '0' }) @IsOptional() @IsString() status: string
}

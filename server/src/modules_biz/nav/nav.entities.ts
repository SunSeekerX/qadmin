import { Type } from 'class-transformer'
import { IsNumber, IsOptional, IsString, Length } from 'class-validator'
import { Column, Entity, PrimaryGeneratedColumn } from 'typeorm'

import { BaseEntity } from 'src/common/base_entity'

@Entity({ name: 'biz_nav_category' })
export class Category extends BaseEntity {
  @PrimaryGeneratedColumn({ comment: '分类ID' }) @Type() @IsNumber() id: number
  @Column({ length: 50, comment: '分类名称和图标' }) @IsString() @Length(2, 50, { message: '分类名称长度必须在2-50个字符之间' }) name: string
  @Column({ comment: '排序', default: 0 }) @IsNumber() sort: number
}

@Entity({ name: 'biz_nav_website' })
export class Website extends BaseEntity {
  @PrimaryGeneratedColumn({ comment: '网站ID' }) @Type() @IsNumber() id: number
  @Column({ length: 100, comment: '网站名称' }) @IsString() name: string
  @Column({ length: 200, comment: '网站描述', default: '' }) @IsString() description: string
  @Column({ length: 255, comment: '网站链接' }) @IsString() url: string
  @Column({ length: 7, nullable: true, comment: '图标背景色' }) @IsString() @IsOptional() color?: string
  @Column({ comment: '排序', default: 0 }) @IsNumber() sort: number
  @Column({ comment: '分类ID' }) @IsNumber() categoryId: number
}

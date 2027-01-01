import { ApiProperty } from '@nestjs/swagger'
import { IsNotEmpty, IsNumber, IsOptional, IsString, Length, IsUrl, Matches } from 'class-validator'
import { Type } from 'class-transformer'

import { PaginationDto } from 'src/common/base_dto'

export class CategoryListDto extends PaginationDto {
  @ApiProperty({ description: '分类名称', required: false }) @IsOptional() @IsString() name?: string
  @ApiProperty({ description: '备注', required: false }) @IsOptional() @IsString() remark?: string
}

export class WebsiteListDto extends PaginationDto {
  @ApiProperty({ description: '网站名称', required: false }) @IsOptional() @IsString() name?: string
  @ApiProperty({ description: '网址', required: false }) @IsOptional() @IsString() url?: string
}

export class CreateCategoryDto {
  @ApiProperty({ description: '分类名称' }) @IsString() @IsNotEmpty({ message: '分类名称不能为空' }) @Length(2, 50, { message: '分类名称长度必须在2-50个字符之间' }) name: string
  @ApiProperty({ description: '排序', required: false }) @IsNumber() @IsOptional() @Type(() => Number) sort?: number
  @ApiProperty({ description: '备注', required: false }) @IsOptional() @IsString() remark?: string
}

export class UpdateCategoryDto {
  @ApiProperty({ description: '分类名称', required: false }) @IsString() @IsOptional() @Length(2, 50, { message: '分类名称长度必须在2-50个字符之间' }) name?: string
  @ApiProperty({ description: '排序', required: false }) @IsNumber() @IsOptional() @Type(() => Number) sort?: number
  @ApiProperty({ description: '备注', required: false }) @IsOptional() @IsString() remark?: string
}

export class CreateWebsiteDto {
  @ApiProperty({ description: '网站名称' }) @IsString() @IsNotEmpty({ message: '网站名称不能为空' }) @Length(2, 100, { message: '网站名称长度必须在2-100个字符之间' }) name: string
  // @IsNotEmpty({ message: '网站描述不能为空' })
  @ApiProperty({ description: '网站描述', required: false }) @IsString() @IsOptional() @Length(2, 200, { message: '网站描述长度必须在2-200个字符之间' }) description?: string
  @ApiProperty({ description: '网站链接' }) @IsString() @IsNotEmpty({ message: '网站链接不能为空' }) @IsUrl({}, { message: '请输入有效的URL地址' }) url: string
  @ApiProperty({ description: '颜色代码', required: false }) @IsString() @IsOptional() @Length(7, 7, { message: '颜色代码长度必须为7个字符' }) @Matches(/^#[0-9A-Fa-f]{6}$/, { message: '颜色代码格式不正确，例如: #FF0000', each: false }) color?: string
  @ApiProperty({ description: '排序', required: false }) @IsNumber() @IsOptional() @Type(() => Number) sort?: number
  @ApiProperty({ description: '分类ID' }) @IsNumber() @IsNotEmpty({ message: '分类ID不能为空' }) @Type(() => Number) categoryId: number
  @ApiProperty({ description: '备注', required: false }) @IsOptional() @IsString() remark?: string
}

export class UpdateWebsiteDto {
  @ApiProperty({ description: '网站名称', required: false }) @IsString() @IsOptional() @Length(2, 100, { message: '网站名称长度必须在2-100个字符之间' }) name?: string
  @ApiProperty({ description: '网站描述', required: false }) @IsString() @IsOptional() @Length(0, 200, { message: '网站描述长度必须在2-200个字符之间' }) description?: string
  @ApiProperty({ description: '网站链接', required: false }) @IsString() @IsOptional() @IsUrl({}, { message: '请输入有效的URL地址' }) url?: string
  @ApiProperty({ description: '颜色代码', required: false }) @IsString() @IsOptional() @Length(7, 7, { message: '颜色代码长度必须为7个字符' }) @Matches(/^#[0-9A-Fa-f]{6}$/, { message: '颜色代码格式不正确，例如: #FF0000', each: false }) color?: string
  @ApiProperty({ description: '排序', required: false }) @IsNumber() @IsOptional() @Type(() => Number) sort?: number
  @ApiProperty({ description: '分类ID', required: false }) @IsNumber() @IsOptional() @Type(() => Number) categoryId?: number
  @ApiProperty({ description: '备注', required: false }) @IsOptional() @IsString() remark?: string
}

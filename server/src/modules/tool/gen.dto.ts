import { ApiProperty } from '@nestjs/swagger'
import { IsArray, IsOptional, IsString } from 'class-validator'

import { PaginationDto } from 'src/common/base_dto'
import { GenTable, GenTableColumn } from './gen.entities'

// 已导入生成表列表查询
export class ReqGenTableListDto extends PaginationDto {
  @ApiProperty({ description: '表名称', required: false }) @IsOptional() @IsString() tableName?: string
  @ApiProperty({ description: '表描述', required: false }) @IsOptional() @IsString() tableComment?: string
}

// DB 待导入表列表查询
export class ReqDbTableListDto extends PaginationDto {
  @ApiProperty({ description: '表名称', required: false }) @IsOptional() @IsString() tableName?: string
  @ApiProperty({ description: '表描述', required: false }) @IsOptional() @IsString() tableComment?: string
}

// 修改生成配置（表 + 字段）。columns 必须带校验装饰器，否则会被全局 ValidationPipe(whitelist) 过滤
export class UpdateGenTableDto extends GenTable {
  @ApiProperty({ description: '字段配置', required: false, type: [GenTableColumn] }) @IsOptional() @IsArray() columns?: GenTableColumn[] = undefined
}

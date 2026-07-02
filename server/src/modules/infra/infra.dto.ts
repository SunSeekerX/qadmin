// infra 模块 DTO 聚合，实体见 infra.entities.ts
// [人工决策-2026-06-20 12:37:04] 见 system.dto.ts 同批次说明

import { ApiProperty, OmitType } from '@nestjs/swagger'
import { Type } from 'class-transformer'
import { IsNumber, IsObject, IsOptional, IsString } from 'class-validator'

import { PaginationDto, ParamsDto } from 'src/common/base_dto'
import { InfraFileConfig } from './infra.entities'

// ========== ReqInfraApiAccessLogListDto ==========

/* 分页查询访问日志 */
export class ReqInfraApiAccessLogListDto extends PaginationDto {
  @ApiProperty({ description: '请求地址', required: false }) @IsOptional() @IsString() requestUrl?: string
  @ApiProperty({ description: '用户编号', required: false }) @IsOptional() @Type() @IsNumber() userId?: number
  @ApiProperty({ description: '时间范围', required: false }) @IsOptional() @IsObject() params?: ParamsDto
}

// ========== ReqInfraApiErrorLogListDto ==========

/* 分页查询错误日志 */
export class ReqInfraApiErrorLogListDto extends PaginationDto {
  @ApiProperty({ description: '请求地址', required: false }) @IsOptional() @IsString() requestUrl?: string
  @ApiProperty({ description: '处理状态', required: false }) @IsOptional() @IsString() processStatus?: string
}

// ========== ReqAddInfraFileConfigDto ==========

/* 新增存储配置 */
export class ReqAddInfraFileConfigDto extends OmitType(InfraFileConfig, ['id'] as const) {}

// ========== ReqUpdateInfraFileConfigDto ==========

/* 编辑存储配置 */
export class ReqUpdateInfraFileConfigDto extends ReqAddInfraFileConfigDto {
  @ApiProperty({ description: '配置编号' }) @Type() @IsNumber() id: number
}

// ========== ReqInfraFileConfigListDto ==========

/* 分页查询存储配置 */
export class ReqInfraFileConfigListDto extends PaginationDto {
  @ApiProperty({ description: '配置名', required: false }) @IsOptional() @IsString() name?: string
}

// ========== ReqInfraFileListDto ==========

/* 分页查询文件 */
export class ReqInfraFileListDto extends PaginationDto {
  @ApiProperty({ description: '文件名', required: false }) @IsOptional() @IsString() name?: string
}

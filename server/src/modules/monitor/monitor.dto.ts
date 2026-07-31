// 监控模块 DTO 聚合，实体见 monitor.entities.ts
// [人工决策-2026-06-20 12:37:04] 见 system.dto.ts 同批次说明

import { ApiProperty, ApiPropertyOptional, OmitType } from '@nestjs/swagger'
import { Type } from 'class-transformer'
import { IsInt, IsNotEmpty, IsNumber, IsObject, IsOptional, IsString, Min } from 'class-validator'

import { PaginationDto, ParamsDto } from 'src/common/base_dto'
import * as entities from './monitor.entities'

// ========== ReqChTableDataDto ==========

export class ReqChTableDataDto extends PaginationDto {
  @ApiProperty({ description: '过滤列', required: false }) @IsOptional() @IsString() filterColumn?: string
  @ApiProperty({ description: '过滤值', required: false }) @IsOptional() @IsString() filterValue?: string
  @ApiProperty({ description: '过滤模式', required: false }) @IsOptional() @IsString() filterMode?: 'like' | 'exact'
}

// ========== ReqMonTableDataDto ==========

// 表数据分页查询
export class ReqMonTableDataDto extends PaginationDto {
  @ApiProperty({ description: '过滤列', required: false }) @IsOptional() @IsString() filterColumn?: string
  @ApiProperty({ description: '过滤值', required: false }) @IsOptional() @IsString() filterValue?: string
  @ApiProperty({ description: '过滤模式', required: false }) @IsOptional() @IsString() filterMode?: 'like' | 'exact' // 默认 like
}

// ========== ReqAddMonJobDto ==========

/* 新增任务列表 */
export class ReqAddMonJobDto extends OmitType(entities.MonJob, ['jobId'] as const) {}

// ========== ReqMonJobListDto ==========

/* 分页查询任务列表 */
export class ReqMonJobListDto extends PaginationDto {
  @ApiProperty({ description: '任务名称', required: false }) @IsOptional() @IsString() jobName?: string
  @ApiProperty({ description: '任务组名', required: false }) @IsOptional() @IsString() jobGroup?: string
  @ApiProperty({ description: '任务状态', required: false }) @IsOptional() @IsString() status?: string
}

// ========== ReqMonJobChangeStatusDto ==========

/* 更新任务状态 */
export class ReqMonJobChangeStatusDto {
  @ApiProperty({ description: '任务id' }) @Type() @IsNumber() jobId: number
  @ApiProperty({ description: '状态' }) @Type() @IsString() status: string
}

// ========== ReqMonJobLogListDto ==========

/* 分页查询任务调度日志 */
export class ReqMonJobLogListDto extends PaginationDto {
  @ApiProperty({ description: '任务名称', required: false }) @IsOptional() @IsString() jobName?: string
  @ApiProperty({ description: '任务组名', required: false }) @IsOptional() @IsString() jobGroup?: string
  @ApiProperty({ description: '执行状态', required: false }) @IsOptional() @IsString() status?: string
  @ApiProperty({ description: '执行时间', required: false }) @IsOptional() @IsObject() params?: ParamsDto
}

// ========== ReqMonJobRunDto ==========

/* 执行一次任务 */
export class ReqMonJobRunDto {
  @ApiProperty({ description: '分组' }) @IsString() jobGroup: string
  @ApiProperty({ description: '任务id' }) @IsNumber() jobId: number
}

// ========== ReqMonOperLogDto ==========

/* 分页查询操作日志 */
export class ReqMonOperLogDto extends PaginationDto {
  @ApiProperty({ description: '系统模块', required: false }) @IsOptional() @IsString() title?: string
  @ApiProperty({ description: '操作人员', required: false }) @IsOptional() @IsString() operName?: string
  @ApiProperty({ description: '类型', required: false }) @IsOptional() @IsString() businessType?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsNumber() status?: number
  @ApiProperty({ description: '操作时间', required: false }) @IsOptional() @IsObject() params?: ParamsDto
}

// ========== ReqMonLogininforDto ==========

/* 分页查询登录日志 */
export class ReqMonLogininforDto extends PaginationDto {
  @ApiProperty({ description: '登录地址', required: false }) @IsOptional() @IsString() ipaddr?: string
  @ApiProperty({ description: '用户名', required: false }) @IsOptional() @IsString() userName?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @Type() @IsString() status?: string
  @ApiProperty({ description: '登录时间', required: false }) @IsOptional() @IsObject() params?: ParamsDto
}

// ========== ReqMonOnlineDto ==========

/* 在线用户查询 */
export class ReqMonOnlineDto {
  @ApiProperty({ description: '登录地址', required: false }) @IsOptional() @IsString() ipaddr?: string
  @ApiProperty({ description: '用户名', required: false }) @IsOptional() @IsString() userName?: string
}

// ========== ResMonOnlineDto ==========

export class ResMonOnlineDto {
  @ApiProperty({ description: '回话编号' }) tokenId: string
  @ApiProperty({ description: '用户名' }) userName: string
  @ApiProperty({ description: '浏览器' }) browser: string
  @ApiProperty({ description: '部门名称' }) deptName: string
  @ApiProperty({ description: '主机' }) ipaddr: string
  @ApiProperty({ description: '登录时间' }) loginTime: string
  @ApiProperty({ description: '操作系统' }) os: string
  @ApiProperty({ description: '会话剩余秒数，-1=无过期时间' }) expireSec: number
  @ApiProperty({ description: '会话过期时刻（UTC，expireSec<0 时为空串）' }) expireTime: string
}

// ========== MonTableSizeTrendDto ==========

export class MonTableSizeTrendDto {
  @ApiProperty({ description: '表名' }) @IsString() @IsNotEmpty() tableName: string
  @ApiPropertyOptional({ description: '天数', default: 7 }) @IsOptional() @Type(() => Number) @IsInt() @Min(1) days?: number
}

// ========== MonRedisMemoryHistoryDto ==========

export class MonRedisMemoryHistoryDto {
  @ApiPropertyOptional({ description: '返回条数', default: 24 }) @IsOptional() @Type(() => Number) @IsInt() @Min(1) limit?: number
}

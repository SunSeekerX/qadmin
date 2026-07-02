import { ApiHideProperty, ApiProperty } from '@nestjs/swagger'
import { Type } from 'class-transformer'
import { IsNumber, IsOptional, IsString } from 'class-validator'

import { DateTime } from './libs'
import { env } from './env'

// ========== PaginationDto ==========

export class PaginationDto {
  @IsOptional() @Type() @IsNumber() public pageNum?: number
  @IsOptional() @Type() @IsNumber() public pageSize?: number
  @IsOptional() @Type() @IsString() public orderByColumn?: string
  @IsOptional() @Type() @IsString() public isAsc?: string
  /* mysql忽略条数 */
  @ApiHideProperty() public skip: number
  /* mysql返回条数 */
  @ApiHideProperty() public take: number
}

// ========== PaginatedDto ==========

export class PaginatedDto<T> {
  /* 总条数 */
  total: number
  @ApiHideProperty() rows: T[]
}

// ========== ParamsDto ==========

export class ParamsDto {
  /* 开始日期 */
  @IsOptional() @IsString() @ApiProperty({ name: 'params[beginTime]', description: '开始时间(含)，按业务时区：YYYY-MM-DD 整天起算、YYYY-MM-DD HH:mm:ss 精确；与 endTime 各自可选', default: DateTime.now().setZone(env.bizTimezone).toFormat('yyyy-MM-dd') }) beginTime?: string
  /* 结束日期 */
  @IsOptional() @IsString() @ApiProperty({ name: 'params[endTime]', description: '结束时间(含)，按业务时区：YYYY-MM-DD 整天止于当日 23:59:59、YYYY-MM-DD HH:mm:ss 精确；与 beginTime 各自可选', default: DateTime.now().setZone(env.bizTimezone).toFormat('yyyy-MM-dd') }) endTime?: string
}

// ========== TreeDataDto ==========

export class TreeDataDto {
  /* id值 */
  id: number
  /* 名称 */
  label: string
  /* 子项数组 */
  // eslint-disable-next-line @typescript-eslint/ban-types
  children?: TreeDataDto[]
}

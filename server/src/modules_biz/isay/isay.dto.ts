import { ApiPropertyOptional, OmitType } from '@nestjs/swagger'
import { IsOptional, IsString } from 'class-validator'

import { PaginationDto } from 'src/common/base_dto'
import * as entities from './isay.entities'

export class ReqAddIsayDto extends OmitType(entities.BizIsay, ['id'] as const) {}

export class ReqUpdateIsayDto extends entities.BizIsay {}

export class ReqIsayListDto extends PaginationDto {
  @ApiPropertyOptional({ description: '状态' }) @IsOptional() @IsString() status?: string
  @ApiPropertyOptional({ description: '关键词搜索' }) @IsOptional() @IsString() keyword?: string
}

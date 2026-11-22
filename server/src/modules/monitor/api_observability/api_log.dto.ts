import { ApiProperty, ApiPropertyOptional } from '@nestjs/swagger'
import { Type } from 'class-transformer'
import { ArrayMaxSize, ArrayMinSize, IsArray, IsBoolean, IsIn, IsInt, IsISO8601, IsObject, IsOptional, IsRFC3339, IsString, Matches, Max, MaxLength, Min, ValidateBy, ValidateIf, ValidateNested } from 'class-validator'

import { ObservabilityRedisKeyLimits } from 'src/modules/sys_redis_keys'

export class MonApiAccessExemptionDto {
  @ApiProperty({ description: '请求方法,* 表示全部' }) @IsIn(['*', 'GET', 'POST', 'PUT', 'PATCH', 'DELETE', 'HEAD', 'OPTIONS']) method: string
  @ApiProperty({ description: '不含 API 前缀和查询参数的路径,* 可匹配任意字符' }) @IsString() @MaxLength(512) @Matches(/^\/[^?\r\n\t ]*$/) path: string
}

export class MonApiAccessConfigDto {
  @ApiProperty({ description: '启用全局访问记录' }) @IsBoolean() enabled: boolean
  @ApiProperty({ description: '慢请求阈值,毫秒,上限按 UInt32 字段容量' }) @IsInt() @Min(1) @Max(4294967295) thresholdMs: number
  @ApiProperty({ description: '流式响应不标记为慢请求' }) @IsBoolean() ignoreStreams: boolean
  @ApiProperty({ description: '慢请求豁免规则', type: [MonApiAccessExemptionDto] }) @IsArray() @ArrayMaxSize(100) @ValidateNested({ each: true }) @Type(() => MonApiAccessExemptionDto) exemptions: MonApiAccessExemptionDto[]
}

export class MonApiAccessQueryDto {
  @ApiPropertyOptional({ description: '最近小时数,最多90天', default: 24 }) @Type(() => Number) @IsInt() @Min(1) @Max(2160) hours = 24
  @ApiPropertyOptional({ description: '每页条数', default: 100 }) @Type(() => Number) @IsInt() @Min(1) @Max(1000) pageSize = 100
  @ApiPropertyOptional({ description: '请求路径包含的文本' }) @IsString() @MaxLength(512) path = ''
  @ApiPropertyOptional({ description: '请求方法' }) @IsIn(['', 'GET', 'POST', 'PUT', 'PATCH', 'DELETE', 'HEAD', 'OPTIONS']) method = ''
  @ApiPropertyOptional({ description: '后端运行时' }) @IsIn(['', 'nestjs', 'go', 'rust']) runtime = ''
  @ApiPropertyOptional({ description: '标记状态' }) @IsIn(['', 'slow', 'normal', 'exempt']) state = ''
  @ApiPropertyOptional({ description: 'HTTP状态码' }) @IsOptional() @Type(() => Number) @IsInt() @Min(0) @Max(599) statusCode?: number
  @ApiPropertyOptional({ description: '最少耗时,毫秒' }) @Type(() => Number) @IsInt() @Min(0) @Max(4294967295) minDuration = 0
  @ApiPropertyOptional({ description: '排序方式', default: 'time' }) @IsIn(['time', 'duration']) sort = 'time'
  @ApiPropertyOptional({ description: '分页游标' }) @IsString() @MaxLength(512) cursor = ''
  @ApiPropertyOptional({ description: '固定查询截止时间,UTC ISO8601' }) @ValidateIf((_object, value) => value !== '') @IsString() @MaxLength(40) @Matches(/^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:\.\d{1,9})?(?:Z|[+-]\d{2}:\d{2})$/) @IsISO8601({ strict: true }) endTime = ''
}

export class MonApiAccessSelectedEventDto {
  @ApiProperty({ description: '记录时间,UTC 毫秒,DateTime64(3) 最大为 2299 年' }) @IsInt() @Min(1) @Max(10413791999999) timestamp: number
  @ApiProperty({ description: '访问记录 ID' }) @IsString() @Matches(/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i) eventId: string
}

export class MonApiAccessDeleteDto {
  @ApiProperty({ description: '选中的访问记录,最多 1000 条', type: [MonApiAccessSelectedEventDto] }) @IsArray() @ArrayMinSize(1) @ArrayMaxSize(1000) @ValidateNested({ each: true }) @Type(() => MonApiAccessSelectedEventDto) records: MonApiAccessSelectedEventDto[]
}

export class FrontendErrorEventDto {
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(128) @Matches(/^([A-Za-z0-9][A-Za-z0-9:_-]*)?$/) eventId?: string
  @ApiPropertyOptional() @IsOptional() @IsInt() @Min(0) @Max(4102444800000) occurredAt?: number
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(64) type?: string
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(4000) message?: string
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(12000) stack?: string
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(1024) path?: string
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(256) route?: string
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(16) method?: string
  @ApiPropertyOptional() @IsOptional() @IsInt() @Min(0) @Max(65535) status?: number
  @ApiPropertyOptional() @IsOptional() @IsInt() @Min(0) @Max(65535) code?: number
  @ApiPropertyOptional() @IsOptional() @IsInt() @Min(0) @Max(4294967295) durationMs?: number
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(128) traceId?: string
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(128) clientRequestId?: string
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(128) release?: string
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(128) sessionId?: string
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(512) userAgent?: string
  @ApiPropertyOptional() @IsOptional() @IsObject()
  @ValidateBy({ name: 'boundedErrorMetadata', validator: { validate: (value: unknown) => { try { return Buffer.byteLength(JSON.stringify(value) ?? '') <= 4000 } catch { return false } } } })
  metadata?: Record<string, unknown>
}

export class FrontendErrorBatchDto {
  @ApiProperty({ type: [FrontendErrorEventDto], maxItems: ObservabilityRedisKeyLimits.BATCH_EVENTS })
  @IsArray()
  @ArrayMaxSize(ObservabilityRedisKeyLimits.BATCH_EVENTS)
  @ValidateNested({ each: true })
  @Type(() => FrontendErrorEventDto)
  events!: FrontendErrorEventDto[]
}

export class ObservabilityErrorQueryDto {
  @ApiPropertyOptional({ enum: ['application', 'access', 'environment', 'layout'] }) @IsOptional() @IsIn(['application', 'access', 'environment', 'layout']) category?: string
  @ApiPropertyOptional({ enum: ['admin', 'client'] }) @IsOptional() @IsIn(['admin', 'client']) app?: string
  @ApiPropertyOptional() @IsOptional() @IsRFC3339() endTime?: string
  @ApiPropertyOptional({ description: '时间范围(小时)', default: 24, maximum: 2160 })
  @IsOptional() @Type(() => Number) @IsInt() @Min(1) @Max(2160) hours?: number
  @ApiPropertyOptional({ enum: ['frontend', 'backend'] }) @IsOptional() @IsIn(['frontend', 'backend']) source?: string
  @ApiPropertyOptional({ enum: ['browser', 'nest', 'go', 'rust'] }) @IsOptional() @IsIn(['browser', 'nest', 'go', 'rust']) runtime?: string
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(64) errorType?: string
  @ApiPropertyOptional() @IsOptional() @IsString() @MaxLength(256) path?: string
  @ApiPropertyOptional() @IsOptional() @Type(() => Number) @IsInt() @Min(0) @Max(65535) statusCode?: number
  @ApiPropertyOptional() @IsString() @MaxLength(512) cursor = ''
  @ApiPropertyOptional() @IsIn(['time', 'duration']) sort = 'time'
  @ApiPropertyOptional({ default: 100, maximum: 1000 }) @IsOptional() @Type(() => Number) @IsInt() @Min(1) @Max(1000) limit?: number
}

export class ObservabilitySelectedEventDto {
  @ApiProperty({ description: '记录时间,UTC 毫秒,DateTime64(3) 最大为 2299 年' }) @IsInt() @Min(1) @Max(10413791999999) timestamp: number
  @ApiProperty({ description: '事件 ID,历史记录可为空' }) @IsString() @MaxLength(128) eventId: string
  @ApiProperty({ description: '错误指纹' }) @IsString() @Matches(/^[0-9a-fA-F]{32}$/) fingerprint: string
}

export class ObservabilityErrorDeleteDto {
  @ApiProperty({ description: '选中的错误记录,最多 1000 条', type: [ObservabilitySelectedEventDto] }) @IsArray() @ArrayMinSize(1) @ArrayMaxSize(1000) @ValidateNested({ each: true }) @Type(() => ObservabilitySelectedEventDto) records: ObservabilitySelectedEventDto[]
}


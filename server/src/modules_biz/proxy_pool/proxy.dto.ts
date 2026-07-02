import { ApiProperty, ApiPropertyOptional } from '@nestjs/swagger'
import { IsString, IsOptional, IsNumber, IsEnum, IsBoolean, IsArray, ValidateNested } from 'class-validator'
import { Type } from 'class-transformer'

import { PaginationDto } from 'src/common/base_dto'
import { ProxyStatus } from './proxy.entities'

// TLS 指纹配置
export class CreateTlsFingerprintProfileDto {
  @ApiProperty({ description: '配置名称' }) @IsString() name: string
  @ApiPropertyOptional({ description: '描述' }) @IsOptional() @IsString() description?: string
  @ApiPropertyOptional({ description: 'OpenSSL cipher 字符串' }) @IsOptional() @IsString() ciphers?: string
  @ApiPropertyOptional({ description: '椭圆曲线' }) @IsOptional() @IsString() ecdhCurve?: string
  @ApiPropertyOptional({ description: '签名算法' }) @IsOptional() @IsString() sigalgs?: string
  @ApiPropertyOptional({ description: 'ALPN 协议列表' }) @IsOptional() @IsArray() alpnProtocols?: string[]
  @ApiPropertyOptional({ description: 'TLS 最低版本' }) @IsOptional() @IsString() minVersion?: string
  @ApiPropertyOptional({ description: 'TLS 最高版本' }) @IsOptional() @IsString() maxVersion?: string
}

export class UpdateTlsFingerprintProfileDto extends CreateTlsFingerprintProfileDto {
  @ApiPropertyOptional({ description: '状态 (1=启用 0=禁用)' }) @IsOptional() @IsNumber() @Type(() => Number) status?: number
  @ApiPropertyOptional({ description: '排序' }) @IsOptional() @IsNumber() @Type(() => Number) sort?: number
}

export class TestTlsFingerprintProfileDto {
  @ApiProperty({ description: '目标主机 (如 api.anthropic.com)' }) @IsString() host: string
  @ApiPropertyOptional({ description: '端口' }) @IsOptional() @IsNumber() @Type(() => Number) port?: number
  @ApiPropertyOptional({ description: 'Profile ID (不传则用默认 TLS)' }) @IsOptional() @IsNumber() @Type(() => Number) profileId?: number
}

// 传输层配置
export class TransportConfigDto {
  @ApiPropertyOptional({ description: '禁用 Nagle 算法' }) @IsOptional() @IsBoolean() tcpNoDelay?: boolean
  @ApiPropertyOptional({ description: 'TCP KeepAlive' }) @IsOptional() @IsBoolean() tcpKeepAlive?: boolean
  @ApiPropertyOptional({ description: 'TCP KeepAlive 初始延迟 (ms)' }) @IsOptional() @IsNumber() @Type(() => Number) tcpKeepAliveInitialDelay?: number
  @ApiPropertyOptional({ description: '最大连接数' }) @IsOptional() @IsNumber() @Type(() => Number) connections?: number
  @ApiPropertyOptional({ description: 'HTTP 管线化深度' }) @IsOptional() @IsNumber() @Type(() => Number) pipelining?: number
  @ApiPropertyOptional({ description: '启用 HTTP/2' }) @IsOptional() @IsBoolean() allowH2?: boolean
  @ApiPropertyOptional({ description: 'HTTP 空闲超时 (ms)' }) @IsOptional() @IsNumber() @Type(() => Number) keepAliveTimeout?: number
  @ApiPropertyOptional({ description: '连接最大生存时间 (ms)' }) @IsOptional() @IsNumber() @Type(() => Number) keepAliveMaxTimeout?: number
  @ApiPropertyOptional({ description: '响应头超时 (ms)' }) @IsOptional() @IsNumber() @Type(() => Number) headersTimeout?: number
  @ApiPropertyOptional({ description: '响应体超时 (ms)' }) @IsOptional() @IsNumber() @Type(() => Number) bodyTimeout?: number
  @ApiPropertyOptional({ description: 'SOCKS 握手超时 (ms)' }) @IsOptional() @IsNumber() @Type(() => Number) socksTimeout?: number
  @ApiPropertyOptional({ description: 'TLS Session 缓存数' }) @IsOptional() @IsNumber() @Type(() => Number) maxCachedSessions?: number
  @ApiPropertyOptional({ description: 'TLS 指纹配置 ID (0=不启用, -1=随机, >0=指定)' }) @IsOptional() @IsNumber() @Type(() => Number) tlsFingerprintProfileId?: number
  @ApiPropertyOptional({ description: 'SOCKS5+TLS 代理证书校验 (false=跳过/自签, true=校验)' }) @IsOptional() @IsBoolean() socksTlsVerify?: boolean
}

// 全局传输配置更新
export class UpdateTransportConfigDto extends TransportConfigDto {}

// 创建代理
export class CreateProxyDto {
  @ApiProperty({ description: '代理名称' }) @IsString() name: string
  @ApiProperty({ description: '代理地址' }) @IsString() url: string
  @ApiPropertyOptional({ description: '备注' }) @IsOptional() @IsString() remark?: string
  @ApiPropertyOptional({ description: '基础权重 (0-100)' }) @IsOptional() @IsNumber() @Type(() => Number) baseWeight?: number
  @ApiPropertyOptional({ description: '代理等级 (1=金牌 2=银牌 3=铜牌)' }) @IsOptional() @IsNumber() @Type(() => Number) tier?: number
  @ApiPropertyOptional({ description: '传输层配置' }) @IsOptional() @ValidateNested() @Type(() => TransportConfigDto) transportConfig?: TransportConfigDto
  // 到期时间为业务时区时间字符串(YYYY-MM-DD HH:mm:ss)，service 转 UTC；空串=清除到期
  @ApiPropertyOptional({ description: '代理到期时间(业务时区时间字符串)' }) @IsOptional() @IsString() expiresAt?: string
  @ApiPropertyOptional({ description: '到期回退模式: none/direct/proxy' }) @IsOptional() @IsString() fallbackMode?: string
  @ApiPropertyOptional({ description: '备用代理 ID(fallbackMode=proxy 时用)' }) @IsOptional() @IsNumber() @Type(() => Number) backupProxyId?: number
  @ApiPropertyOptional({ description: '到期前预警天数(0=不预警)' }) @IsOptional() @IsNumber() @Type(() => Number) expiryWarnDays?: number
}

// 更新代理
export class UpdateProxyDto {
  @ApiPropertyOptional({ description: '代理名称' }) @IsOptional() @IsString() name?: string
  @ApiPropertyOptional({ description: '代理地址' }) @IsOptional() @IsString() url?: string
  @ApiPropertyOptional({ description: '状态', enum: ProxyStatus }) @IsOptional() @IsEnum(ProxyStatus) @Type(() => Number) status?: ProxyStatus
  @ApiPropertyOptional({ description: '备注' }) @IsOptional() @IsString() remark?: string
  @ApiPropertyOptional({ description: '基础权重 (0-100)' }) @IsOptional() @IsNumber() @Type(() => Number) baseWeight?: number
  @ApiPropertyOptional({ description: '代理等级 (1=金牌 2=银牌 3=铜牌)' }) @IsOptional() @IsNumber() @Type(() => Number) tier?: number
  @ApiPropertyOptional({ description: '传输层配置' }) @IsOptional() @ValidateNested() @Type(() => TransportConfigDto) transportConfig?: TransportConfigDto
  // 到期时间为业务时区时间字符串(YYYY-MM-DD HH:mm:ss)，service 转 UTC；空串=清除到期
  @ApiPropertyOptional({ description: '代理到期时间(业务时区时间字符串)' }) @IsOptional() @IsString() expiresAt?: string
  @ApiPropertyOptional({ description: '到期回退模式: none/direct/proxy' }) @IsOptional() @IsString() fallbackMode?: string
  @ApiPropertyOptional({ description: '备用代理 ID(fallbackMode=proxy 时用)' }) @IsOptional() @IsNumber() @Type(() => Number) backupProxyId?: number
  @ApiPropertyOptional({ description: '到期前预警天数(0=不预警)' }) @IsOptional() @IsNumber() @Type(() => Number) expiryWarnDays?: number
}

// 查询代理
export class QueryProxyDto extends PaginationDto {
  @ApiPropertyOptional({ description: '代理名称' }) @IsOptional() @IsString() name?: string
  @ApiPropertyOptional({ description: '状态', enum: ProxyStatus }) @IsOptional() @IsEnum(ProxyStatus) @Type(() => Number) status?: ProxyStatus
  @ApiPropertyOptional({ description: '健康状态' }) @IsOptional() @IsNumber() @Type(() => Number) isHealthy?: number
  @ApiPropertyOptional({ description: '分组ID' }) @IsOptional() @IsNumber() @Type(() => Number) groupId?: number
}

// 创建分组
export class CreateProxyGroupDto {
  @ApiProperty({ description: '分组名称' }) @IsString() name: string
  @ApiPropertyOptional({ description: '描述' }) @IsOptional() @IsString() description?: string
  @ApiPropertyOptional({ description: '状态' }) @IsOptional() @IsNumber() @Type(() => Number) status?: number
  @ApiPropertyOptional({ description: '排序' }) @IsOptional() @IsNumber() @Type(() => Number) sort?: number
  @ApiPropertyOptional({ description: '传输层配置' }) @IsOptional() @ValidateNested() @Type(() => TransportConfigDto) transportConfig?: TransportConfigDto
}

// 更新分组
export class UpdateProxyGroupDto {
  @ApiPropertyOptional({ description: '分组名称' }) @IsOptional() @IsString() name?: string
  @ApiPropertyOptional({ description: '描述' }) @IsOptional() @IsString() description?: string
  @ApiPropertyOptional({ description: '状态' }) @IsOptional() @IsNumber() @Type(() => Number) status?: number
  @ApiPropertyOptional({ description: '排序' }) @IsOptional() @IsNumber() @Type(() => Number) sort?: number
  @ApiPropertyOptional({ description: '传输层配置' }) @IsOptional() @ValidateNested() @Type(() => TransportConfigDto) transportConfig?: TransportConfigDto
}

// 更新健康检查配置
export class UpdateHealthCheckConfigDto {
  @ApiPropertyOptional({ description: '定时健康检查开关' }) @IsOptional() @IsBoolean() cronEnabled?: boolean
}

// ClickHouse 统计查询
export class ProxyStatsDashboardDto {
  @ApiPropertyOptional({ description: '时间范围: 1h|6h|24h|7d' }) @IsOptional() @IsString() timeRange?: string
}

export class ProxyStatsQueryDto {
  @ApiPropertyOptional({ description: '时间范围: 1h|6h|24h|7d' }) @IsOptional() @IsString() timeRange?: string
  @ApiPropertyOptional({ description: 'Context Key 过滤' }) @IsOptional() @IsString() contextKey?: string
}

export class ProxySwitchLogQueryDto extends PaginationDto {
  @ApiPropertyOptional({ description: '代理ID' }) @IsOptional() @IsNumber() @Type(() => Number) proxyId?: number
  @ApiPropertyOptional({ description: '切换来源' }) @IsOptional() @IsString() switchSource?: string
  @ApiPropertyOptional({ description: 'Context Key' }) @IsOptional() @IsString() contextKey?: string
}

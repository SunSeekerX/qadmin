import { Type } from 'class-transformer'
import { IsNumber, IsString, IsOptional } from 'class-validator'
import { Column, Entity, PrimaryGeneratedColumn, Index } from 'typeorm'
import { ApiProperty, ApiPropertyOptional } from '@nestjs/swagger'

import { TenantBaseEntity } from 'src/common/tenant_base_entity'
import { TransportConfig } from './proxy_pool_core'

// 代理状态
export enum ProxyStatus {
  ENABLED = 1,
  DISABLED = 2,
  FAULT = 3,
}

// 代理池表
@Entity({ name: 'biz_proxy' })
@Index('idx_proxy_status', ['status', 'isHealthy'])
@Index('idx_proxy_tenant', ['tenantId', 'id'])
export class ProxyPool extends TenantBaseEntity {
  @PrimaryGeneratedColumn({ comment: '代理ID' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '代理ID' }) id: number
  @Column({ length: 100, comment: '代理名称' }) @IsString() @ApiProperty({ description: '代理名称' }) name: string
  @Column({ length: 500, comment: '代理地址 (http://host:port 或 socks5://user:pass@host:port)' }) @IsString() @ApiProperty({ description: '代理地址' }) url: string
  // 状态
  @Column({ type: 'tinyint', default: ProxyStatus.ENABLED, comment: '状态 (1=启用 2=禁用 3=故障)' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '状态', enum: ProxyStatus }) status: ProxyStatus
  @Column({ name: 'is_healthy', type: 'tinyint', default: 1, comment: '健康状态 (1=健康 0=不健康)' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '健康状态' }) isHealthy: number
  @Column({ name: 'last_health_check', type: 'datetime', nullable: true, comment: '最后健康检查时间' }) @ApiPropertyOptional({ description: '最后健康检查时间' }) lastHealthCheck: Date
  @Column({ name: 'health_check_failures', type: 'int', default: 0, comment: '连续健康检查失败次数' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '连续健康检查失败次数' }) healthCheckFailures: number
  // 统计
  @Column({ name: 'total_requests', type: 'bigint', default: 0, comment: '总请求数' }) @Type(() => Number) @ApiProperty({ description: '总请求数' }) totalRequests: number
  @Column({ name: 'success_requests', type: 'bigint', default: 0, comment: '成功请求数' }) @Type(() => Number) @ApiProperty({ description: '成功请求数' }) successRequests: number
  @Column({ name: 'avg_latency_ms', type: 'int', default: 0, comment: '平均延迟(ms)' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '平均延迟(ms)' }) avgLatencyMs: number
  @Column({ name: 'base_weight', type: 'int', default: 30, comment: '基础权重 (0-100), Tier1=100 Tier2=60 Tier3=30' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '基础权重' }) baseWeight: number
  @Column({ type: 'tinyint', default: 3, comment: '代理等级 (1=金牌 2=银牌 3=铜牌)' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '代理等级' }) tier: number
  @Column({ name: 'soft_concurrency_limit', type: 'int', default: 0, comment: '软并发上限（延迟拐点）' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '软并发上限' }) softConcurrencyLimit: number
  @Column({ name: 'hard_concurrency_limit', type: 'int', default: 0, comment: '硬并发上限（失败拐点）' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '硬并发上限' }) hardConcurrencyLimit: number
  @Column({ name: 'last_capacity_probe', type: 'datetime', nullable: true, comment: '上次容量探测时间' }) @ApiPropertyOptional({ description: '上次容量探测时间' }) lastCapacityProbe: Date
  @Column({ name: 'transport_config', type: 'json', nullable: true, comment: '传输层配置 (per-proxy override)' }) @IsOptional() @ApiPropertyOptional({ description: '传输层配置' }) transportConfig: TransportConfig | null
  // 代理到期回退（到期后把绑定账号切到备用代理或直连，事后可一键恢复）
  @Column({ name: 'expires_at', type: 'datetime', nullable: true, comment: '代理到期时间(空=永不过期)' }) @IsOptional() @ApiPropertyOptional({ description: '代理到期时间' }) expiresAt: Date
  @Column({ name: 'fallback_mode', length: 20, default: 'none', comment: '到期回退模式: none(不动)/direct(直连)/proxy(切备用)' }) @IsString() @ApiProperty({ description: '到期回退模式' }) fallbackMode: string
  @Column({ name: 'backup_proxy_id', type: 'int', nullable: true, comment: '备用代理 ID(fallback_mode=proxy 时用)' }) @Type(() => Number) @IsNumber() @IsOptional() @ApiPropertyOptional({ description: '备用代理 ID' }) backupProxyId: number
  @Column({ name: 'expiry_warn_days', type: 'int', default: 0, comment: '到期前预警天数(0=不预警)' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '到期前预警天数' }) expiryWarnDays: number
}

// 代理分组
@Entity({ name: 'biz_proxy_group' })
@Index('idx_proxy_group_tenant', ['tenantId', 'sort', 'id'])
export class ProxyGroup extends TenantBaseEntity {
  @PrimaryGeneratedColumn({ comment: '分组ID' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '分组ID' }) id: number
  @Column({ length: 100, comment: '分组名称' }) @IsString() @ApiProperty({ description: '分组名称' }) name: string
  @Column({ length: 500, nullable: true, comment: '描述' }) @IsOptional() @IsString() @ApiPropertyOptional({ description: '描述' }) description: string
  @Column({ type: 'tinyint', default: 1, comment: '状态 (1=启用 0=禁用)' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '状态' }) status: number
  @Column({ type: 'int', default: 0, comment: '排序' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '排序' }) sort: number
  @Column({ name: 'transport_config', type: 'json', nullable: true, comment: '传输层配置 (per-group override)' }) @IsOptional() @ApiPropertyOptional({ description: '传输层配置' }) transportConfig: TransportConfig | null
}

// 代理-分组关联
@Entity({ name: 'biz_proxy_group_rel' })
@Index('idx_proxy_group_rel_proxy', ['proxyId'])
@Index('idx_proxy_group_rel_group', ['groupId'])
@Index('idx_proxy_group_rel_tenant', ['tenantId', 'proxyId'])
export class ProxyGroupRel extends TenantBaseEntity {
  @PrimaryGeneratedColumn() @Type(() => Number) @IsNumber() id: number
  @Column({ name: 'proxy_id', comment: '代理ID' }) @Type(() => Number) @IsNumber() proxyId: number
  @Column({ name: 'group_id', comment: '分组ID' }) @Type(() => Number) @IsNumber() groupId: number
}

// TLS 指纹配置
@Entity({ name: 'biz_tls_fingerprint_profile' })
@Index('idx_tls_profile_tenant', ['tenantId', 'id'])
export class TlsFingerprintProfile extends TenantBaseEntity {
  @PrimaryGeneratedColumn({ comment: 'ID' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: 'ID' }) id: number
  @Column({ length: 100, comment: '配置名称' }) @IsString() @ApiProperty({ description: '配置名称' }) name: string
  @Column({ length: 500, nullable: true, comment: '描述' }) @IsOptional() @IsString() @ApiPropertyOptional({ description: '描述' }) description: string
  @Column({ type: 'text', nullable: true, comment: 'OpenSSL cipher 字符串' }) @IsOptional() @IsString() @ApiPropertyOptional({ description: 'OpenSSL cipher 字符串' }) ciphers: string
  @Column({ name: 'ecdh_curve', length: 500, nullable: true, comment: '椭圆曲线 (如 X25519:P-256:P-384)' }) @IsOptional() @IsString() @ApiPropertyOptional({ description: '椭圆曲线' }) ecdhCurve: string
  @Column({ length: 500, nullable: true, comment: '签名算法' }) @IsOptional() @IsString() @ApiPropertyOptional({ description: '签名算法' }) sigalgs: string
  @Column({ name: 'alpn_protocols', type: 'json', nullable: true, comment: 'ALPN 协议列表' }) @IsOptional() @ApiPropertyOptional({ description: 'ALPN 协议列表' }) alpnProtocols: string[]
  @Column({ name: 'min_version', length: 20, nullable: true, comment: 'TLS 最低版本 (TLSv1.2 | TLSv1.3)' }) @IsOptional() @IsString() @ApiPropertyOptional({ description: 'TLS 最低版本' }) minVersion: string
  @Column({ name: 'max_version', length: 20, nullable: true, comment: 'TLS 最高版本 (TLSv1.2 | TLSv1.3)' }) @IsOptional() @IsString() @ApiPropertyOptional({ description: 'TLS 最高版本' }) maxVersion: string
  @Column({ name: 'enable_grease', type: 'tinyint', default: 0, comment: 'Go utls: 启用 GREASE' }) @Type(() => Number) @IsOptional() @IsNumber() @ApiPropertyOptional({ description: '启用 GREASE' }) enableGrease: number
  @Column({ name: 'cipher_suites_raw', type: 'json', nullable: true, comment: 'Go utls: cipher suite uint16 数组' }) @IsOptional() @ApiPropertyOptional({ description: 'cipher suite uint16 数组' }) cipherSuitesRaw: number[]
  @Column({ name: 'curves_raw', type: 'json', nullable: true, comment: 'Go utls: 椭圆曲线 uint16 数组' }) @IsOptional() @ApiPropertyOptional({ description: '椭圆曲线 uint16 数组' }) curvesRaw: number[]
  @Column({ name: 'point_formats', type: 'json', nullable: true, comment: 'Go utls: point format uint16 数组' }) @IsOptional() @ApiPropertyOptional({ description: 'point format uint16 数组' }) pointFormats: number[]
  @Column({ name: 'signature_algs_raw', type: 'json', nullable: true, comment: 'Go utls: 签名算法 uint16 数组' }) @IsOptional() @ApiPropertyOptional({ description: '签名算法 uint16 数组' }) signatureAlgsRaw: number[]
  @Column({ name: 'supported_versions', type: 'json', nullable: true, comment: 'Go utls: 支持的 TLS 版本 uint16 数组' }) @IsOptional() @ApiPropertyOptional({ description: '支持的 TLS 版本 uint16 数组' }) supportedVersions: number[]
  @Column({ name: 'key_share_groups', type: 'json', nullable: true, comment: 'Go utls: key share 分组 uint16 数组' }) @IsOptional() @ApiPropertyOptional({ description: 'key share 分组 uint16 数组' }) keyShareGroups: number[]
  @Column({ name: 'psk_modes', type: 'json', nullable: true, comment: 'Go utls: PSK 模式 uint16 数组' }) @IsOptional() @ApiPropertyOptional({ description: 'PSK 模式 uint16 数组' }) pskModes: number[]
  @Column({ type: 'json', nullable: true, comment: 'Go utls: 扩展 ID uint16 数组(按发送顺序)' }) @IsOptional() @ApiPropertyOptional({ description: '扩展 ID uint16 数组' }) extensions: number[]
  @Column({ name: 'is_builtin', type: 'tinyint', default: 0, comment: '内置配置(不可删)' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '内置配置' }) isBuiltin: number
  @Column({ type: 'tinyint', default: 1, comment: '状态 (1=启用 0=禁用)' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '状态' }) status: number
  @Column({ type: 'int', default: 0, comment: '排序' }) @Type(() => Number) @IsNumber() @ApiProperty({ description: '排序' }) sort: number
}

// 代理池模块配置
@Entity({ name: 'biz_proxy_config' })
@Index('uk_config_key', ['tenantId', 'configKey'], { unique: true })
export class ProxyConfig extends TenantBaseEntity {
  @PrimaryGeneratedColumn({ comment: 'ID' }) @Type(() => Number) @IsNumber() id: number
  @Column({ name: 'config_key', length: 50, comment: '配置键' }) @IsString() configKey: string
  @Column({ name: 'config_value', length: 255, nullable: true, comment: '配置值' }) @IsOptional() @IsString() configValue: string
  @Column({ length: 255, nullable: true, comment: '描述' }) @IsOptional() @IsString() description: string
  @Column({ name: 'config_json', type: 'json', nullable: true, comment: 'JSON 配置' }) @IsOptional() configJson: Record<string, any>
}

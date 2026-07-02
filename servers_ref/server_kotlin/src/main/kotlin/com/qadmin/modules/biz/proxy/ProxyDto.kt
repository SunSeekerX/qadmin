package com.qadmin.modules.biz.proxy

import com.qadmin.common.PageQuery

// 代理池 DTO（对标 NestJS proxy.dto.ts）。控制器薄壳，字段全可空，service 只覆盖提交字段。

// 查询代理（分页 + 过滤）
class QueryProxyDto : PageQuery() {
    var name: String? = null
    var status: Int? = null
    var isHealthy: Int? = null
    var groupId: Int? = null
}

// 创建代理
class CreateProxyDto {
    var name: String? = null
    var url: String? = null
    var remark: String? = null
    var baseWeight: Int? = null
    var tier: Int? = null
    var transportConfig: MutableMap<String, Any?>? = null
    // 业务时区时间字符串(YYYY-MM-DD HH:mm:ss)，service 转 UTC；空串=清除到期
    var expiresAt: String? = null
    var fallbackMode: String? = null
    var backupProxyId: Int? = null
    var expiryWarnDays: Int? = null
}

// 更新代理（全部可选）
class UpdateProxyDto {
    var name: String? = null
    var url: String? = null
    var status: Int? = null
    var remark: String? = null
    var baseWeight: Int? = null
    var tier: Int? = null
    var transportConfig: MutableMap<String, Any?>? = null
    var expiresAt: String? = null
    var fallbackMode: String? = null
    var backupProxyId: Int? = null
    var expiryWarnDays: Int? = null
}

// 批量创建条目
class CreateProxyItemDto {
    var name: String? = null
    var url: String? = null
}

class CreateManyProxyDto {
    var items: List<CreateProxyItemDto>? = null
}

// 创建/更新分组
class CreateProxyGroupDto {
    var name: String? = null
    var description: String? = null
    var status: Int? = null
    var sort: Int? = null
    var transportConfig: MutableMap<String, Any?>? = null
}

class UpdateProxyGroupDto {
    var name: String? = null
    var description: String? = null
    var status: Int? = null
    var sort: Int? = null
    var transportConfig: MutableMap<String, Any?>? = null
}

// 批量获取代理分组
class ProxiesGroupsBatchDto {
    var proxyIds: List<Int>? = null
}

// 设置代理分组
class SetProxyGroupsDto {
    var groupIds: List<Int>? = null
}

// 健康检查配置更新
class UpdateHealthCheckConfigDto {
    var cronEnabled: Boolean? = null
}

// 传输层配置（全局默认 / per-proxy / per-group 通用形状，仅做透传）
class UpdateTransportConfigDto {
    var tcpNoDelay: Boolean? = null
    var tcpKeepAlive: Boolean? = null
    var tcpKeepAliveInitialDelay: Int? = null
    var connections: Int? = null
    var pipelining: Int? = null
    var allowH2: Boolean? = null
    var keepAliveTimeout: Int? = null
    var keepAliveMaxTimeout: Int? = null
    var headersTimeout: Int? = null
    var bodyTimeout: Int? = null
    var socksTimeout: Int? = null
    var maxCachedSessions: Int? = null
    var tlsFingerprintProfileId: Int? = null
    var socksTlsVerify: Boolean? = null
}

// TLS 指纹配置创建/更新
class CreateTlsFingerprintProfileDto {
    var name: String? = null
    var description: String? = null
    var ciphers: String? = null
    var ecdhCurve: String? = null
    var sigalgs: String? = null
    var alpnProtocols: MutableList<String>? = null
    var minVersion: String? = null
    var maxVersion: String? = null
}

class UpdateTlsFingerprintProfileDto {
    var name: String? = null
    var description: String? = null
    var ciphers: String? = null
    var ecdhCurve: String? = null
    var sigalgs: String? = null
    var alpnProtocols: MutableList<String>? = null
    var minVersion: String? = null
    var maxVersion: String? = null
    var status: Int? = null
    var sort: Int? = null
}

class TestTlsFingerprintProfileDto {
    var host: String? = null
    var port: Int? = null
    var profileId: Int? = null
}

// 批量检查 URL
class BatchCheckUrlsDto {
    var urls: List<String>? = null
}

// ClickHouse 统计查询
class ProxyStatsDashboardDto {
    var timeRange: String? = null
}

class ProxyStatsQueryDto {
    var timeRange: String? = null
    var contextKey: String? = null
}

class ProxySwitchLogQueryDto : PageQuery() {
    var proxyId: Int? = null
    var switchSource: String? = null
    var contextKey: String? = null
}

// 压测请求（对齐 NestJS StressTestRequest，全可空，service 内 clamp）
class StressTestRequestDto {
    var proxyId: Int? = null
    var targetUrl: String? = null
    var method: String? = null
    var mode: String? = null
    var concurrency: Int? = null
    var totalCount: Int? = null
    var durationSec: Int? = null
    var timeoutSec: Int? = null
    var steps: List<Int>? = null
    var stepSeconds: Int? = null
    var bandwidthUrl: String? = null
    var bandwidthSamples: Int? = null
    var errorThreshold: Int? = null
    var latencyThreshold: Int? = null
    var socksSamples: Int? = null
    var keepAliveSec: Int? = null
}
